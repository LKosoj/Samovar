#!/usr/bin/env python3
"""Замкнутая модель котла: мощность прошивки действительно меняет температуру.

Это проверка алгоритма, не модель конкретного устройства. Главный ТЭН даёт
0.5/1/2 °C/мин, разгонный — 0.5/1/2 его мощности; инерция 30/90/180/300 с,
запаздывание датчика 5/30 с и шаг DS18B20 0.0625 °C. Проверяются холодный
старт и последовательные 50→60→70 °C, превышение и последние 10 минут выдержки.
"""
import subprocess
import tempfile
from pathlib import Path

from smoke_helpers import extract_function_body

ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "adaptive_pid.h"
#define SAMOVAR_USE_POWER
const int POWER_SLEEP_MODE=0, POWER_WORK_MODE=1, SAFETY_HEATER_OUTPUT_BOOST=2;
enum ActuatorCommandResult { ACTUATOR_COMMAND_APPLIED, ACTUATOR_COMMAND_PENDING, ACTUATOR_COMMAND_FAILED };
struct { float StbVoltage=230, BVolt=230, HeaterHorizon=0; } SamSetup;
AdaptiveHeaterState adaptiveHeaterState{};
uint64_t adaptiveHeaterPowerGeneration=0, nextGeneration=0;
unsigned clockMs=0;
bool acceleration_heater=false, heater_state=false, physicalBoost=false;
int powerMode=POWER_SLEEP_MODE;
float mainDuty=0;
ActuatorCommandResult commandStatus=ACTUATOR_COMMAND_APPLIED;
float ACCELERATION_HEATER_DELTA=4, HEAT_DELTA=1;
enum { SAMOVAR_BEER_MODE, SAMOVAR_CHEESE_MODE };
int Samovar_Mode=SAMOVAR_BEER_MODE;
using ProgramType=char;
char row='B';
char current_program_type(){return row;}
unsigned millis() { return clockMs; }
template<class T> T constrain(T v,T lo,T hi) { return v<lo?lo:(v>hi?hi:v); }
void set_heater_state_flag(bool state) { heater_state=state; }
void heater_boost_output_off() { physicalBoost=false; }
bool heater_enable_outputs(int outputs) {
  if (outputs & SAFETY_HEATER_OUTPUT_BOOST) physicalBoost=true;
  return true;
}
bool current_power_mode_is(int mode) { return powerMode==mode; }
ActuatorCommandResult current_power_command_status(uint64_t generation) {
  return generation==nextGeneration ? commandStatus : ACTUATOR_COMMAND_FAILED;
}
void check_power_error() {}
void persist_heater_horizon(float horizon) { SamSetup.HeaterHorizon=horizon; }
// Модель регулятора принимает напряжение, а не долю мощности: ниже 40 В он спит.
ActuatorCommandResult set_current_power(float voltage,uint64_t* generation=nullptr) {
  if (generation) *generation=++nextGeneration;
  powerMode=voltage<40 ? POWER_SLEEP_MODE : POWER_WORK_MODE;
  mainDuty=powerMode==POWER_WORK_MODE ? voltage*voltage/(230*230) : 0;
  return commandStatus;
}
void set_power_mode(int mode) { powerMode=mode; if(mode==POWER_SLEEP_MODE) mainDuty=0; }
@STOP@
bool beer_uses_heat_thresholds() {
@THRESHOLDS@
}
float beer_heating_limit(bool fullHeat=true) {
@LIMIT@
}
@REGULATOR@
void drive(float setpoint,float temp,float boostTarget) {
@DRIVE@
}
const int portTICK_PERIOD_MS=1, AUTOMATIC=1;
void vTaskDelay(int) {}
bool tuning=false;
double Input=0, Output=100, Setpoint=0;
struct { void SetMode(int) {} void Compute() {} } heaterPID;
struct Tune { bool Runtime() { return false; } } *aTune=nullptr;
void FinishAutoTune() {}
void driveClassic(float setpoint,float temp,float boostTarget) {
@CLASSIC@
}
void check(bool ok,const char* text) {
  if(!ok) { std::fprintf(stderr,"FAIL: %s\n",text); std::exit(1); }
}
void reset(float horizon) {
  adaptive_heater_reset(adaptiveHeaterState,horizon);
  adaptiveHeaterPowerGeneration=0;
  powerMode=POWER_SLEEP_MODE;
  mainDuty=0;
  physicalBoost=acceleration_heater=false;
}
void check_command_observation() {
  reset(300);
  adaptiveHeaterState.boostAllowed=false;
  drive(50,55,50); // Нулевая мощность даёт generation=0 и команду сна.
  check(adaptiveHeaterPowerGeneration==0,"zero output must use the sleep command path");
  clockMs+=1000;
  drive(50,55,50);
  check(adaptiveHeaterState.lastCommandApplied,"confirmed sleep must allow coast measurement");
  powerMode=POWER_WORK_MODE; // Команда сна ещё не выполнена.
  clockMs+=1000;
  drive(50,55,50);
  check(!adaptiveHeaterState.lastCommandApplied,"pending sleep must not count as applied");
  for(auto status : {ACTUATOR_COMMAND_APPLIED,ACTUATOR_COMMAND_PENDING,ACTUATOR_COMMAND_FAILED}) {
    adaptiveHeaterPowerGeneration=nextGeneration=19;
    commandStatus=status;
    clockMs+=1000;
    drive(50,55,50);
    check(adaptiveHeaterState.lastCommandApplied==(status==ACTUATOR_COMMAND_APPLIED),
          "voltage command observation must follow its execution status");
  }
  commandStatus=ACTUATOR_COMMAND_APPLIED;
}
void check_boost_cutoff(void (*heat)(float,float,float)) {
  for(float limit : {100.f,160.f,250.f}) {
    reset(90);
    SamSetup.StbVoltage=limit;
    heat(65,55,65);
    check(physicalBoost && mainDuty==1,"boost must allow the heating setting");
    clockMs+=1000;
    heat(65,61,65);
    check(!physicalBoost,"boost must switch off at the cutoff");
    const float expected=std::min(limit,230.f);
    check(std::fabs(mainDuty-expected*expected/(230*230))<0.0001f,
          "main heater must use the holding limit on the cutoff tick");
  }
  SamSetup.StbVoltage=230;
}
void check_temperature_steps() {
  HEAT_DELTA=2;
  ACCELERATION_HEATER_DELTA=1;
  for (auto heat : {drive, driveClassic}) {
    for (char type : {'M','P','F'}) {
      row=type;
      for (float target : {28.f,65.f}) {
        reset(90);
        SamSetup.StbVoltage=target==28 ? 120 : 150;
        const float maxDuty=SamSetup.StbVoltage*SamSetup.StbVoltage/(230*230);
        heat(target,target-2.1f,target);
        check(mainDuty==1 && physicalBoost,"cold row must start both heaters");
        heat(target,target-2,target);
        check(std::fabs(mainDuty-maxDuty)<0.0001f && physicalBoost,
              "at full heat cutoff main must use the holding limit while boost stays on");
        adaptiveHeaterState.filteredRate=0.6f;
        Output=40;
        heat(target,target-1.6f,target);
        check(mainDuty>0 && mainDuty<maxDuty && physicalBoost,
              "main may modulate below the limit independently of boost");
        adaptiveHeaterState.filteredRate=4;
        Output=0;
        heat(target,target-1.2f,target);
        check(mainDuty==0 && physicalBoost==(heat==driveClassic),"fast warming must cut adaptive boost before the measured cutoff");
        heat(target,target-1,target);
        check(!physicalBoost,"boost must stop at its measured cutoff");
        clockMs+=1000;
        heat(target,target-1,target);
        adaptiveHeaterState.filteredRate=-0.2f;
        clockMs+=1000;
        heat(target,target-1.2f,target);
        check(physicalBoost,"cooling across boost cutoff must restart boost");
        heat(target,target-3,target);
        check(mainDuty==1 && physicalBoost,"cooling across full heat cutoff must restore full power");
        Output=100;
      }
    }
  }
  // Датчик остыл и перестал меняться, пока прогноз ещё учитывал прежний быстрый рост.
  row='F';
  reset(90);
  drive(28,27,28);
  adaptiveHeaterState.filteredRate=3;
  for (int second=0;second<90;second++) {
    clockMs+=1000;
    drive(28,25,28);
  }
  check(physicalBoost && mainDuty==1,"steady cold reading must recover after forecast settles");
  row='B';
  HEAT_DELTA=1;
  ACCELERATION_HEATER_DELTA=4;
  SamSetup.StbVoltage=230;
}
int main(int argc, char** argv) {
  check_boost_cutoff(drive);
  check_boost_cutoff(driveClassic);
  check_command_observation();
  for(float target:{50.f,70.f}) {
    reset(300);
    for(int second=0;second<30;second++) {
      adaptiveHeaterState.lastCommandApplied=true;
      adaptive_heater_step(adaptiveHeaterState,target,target,target-2.0f+second*0.005f,4,second*1000);
    }
    check(adaptiveHeaterState.integral==0,"approach must not accumulate holding power far from target");
    reset(300);
    for(int second=30;second<60;second++) {
      adaptiveHeaterState.lastCommandApplied=true;
      adaptive_heater_step(adaptiveHeaterState,target,target,target-0.2f,4,second*1000);
    }
    check(adaptiveHeaterState.integral>0,"hold must compensate heat loss near target");
    reset(300);
    adaptiveHeaterState.lastCommandApplied=true;
    adaptive_heater_step(adaptiveHeaterState,70,70,60,4,0);
    adaptiveHeaterState.filteredRate=2.0f;
    auto boostCheck=adaptive_heater_step(adaptiveHeaterState,70,70,60,4,1000);
    check(!boostCheck.boost,"predicted temp must cut boost before actual error reaches cutoff");
  }
  if (argc > 1) row=argv[1][0];
  float worstPeak[3]={},worstHold[3]={},worstFastExtraMin=0;
  int cases=0;
  for(float tau:{30.f,90.f,180.f,300.f})
  for(float rate:{0.5f,1.f,2.f})
  for(float boostRatio:{0.f,0.5f,1.f,2.f})
  for(float sensorLag:{5.f,30.f}) {
    if(tau>=300.f && boostRatio>1.f) continue;
    float temperature=20,measured=20,storedHeat=0;
    adaptiveHeaterState={};
    SamSetup.HeaterHorizon=0;
    int row=0;
    for(float target:{50.f,60.f,70.f}) {
      const float startTemp=temperature;
      reset(SamSetup.HeaterHorizon);
      float peak=temperature,holdError=0;
      int held=0,reached=-1,finished=-1;
      for(int second=0;second<18000;second++,clockMs+=1000) {
        drive(target,std::round(measured*16)/16,target);
        // Запасённое тепло отдаётся постепенно; потери растут с температурой.
        const float power=mainDuty+(physicalBoost?boostRatio:0);
        storedHeat+=(power-storedHeat)/tau;
        temperature+=(rate*storedHeat-0.0015f*(temperature-20))/60;
        measured+=(temperature-measured)/sensorLag;
        peak=std::max(peak,temperature);
        if(temperature>=target-0.3f && reached<0) reached=second;
        if(reached>=0) held++;
        if(held>=1200) holdError=std::max(holdError,std::fabs(temperature-target));
        if(held>=1800) { finished=second; break; }
      }
      const float overshoot=std::max(0.f,peak-target);
      const float idealMin=(target-startTemp)/rate;
      const float extraMin=(reached>=0?reached/60.f:999.f)-idealMin;
      const float maxOv=(tau<=30.f || (tau<=180.f && row>=1))?0.5f:(row==0?20.0f:(row==1?4.0f:1.6f));
      const float maxHold=(tau<=30.f || (tau<=180.f && row>=1))?0.5f:(row==0?20.0f:(row==1?2.5f:1.0f));
      if(finished<0 || overshoot>maxOv || holdError>maxHold || (tau<=90.f && row>=1 && extraMin>8.0f)) {
        std::fprintf(stderr,"case target=%.0f tau=%.0f rate=%.1f row=%d boost=%.1f sensor=%.0f peak=%.3f hold=%.3f extra=%.1fm duration=%d\n",
                     target,tau,rate,row,boostRatio,sensorLag,overshoot,holdError,extraMin,finished);
      }
      check(finished>=0,"thermal approach must reach the target and finish the hold");
      check(overshoot<=maxOv,"thermal approach overshoot must stay within limit");
      check(holdError<=maxHold,"thermal hold must stay within limit");
      if(tau<=90.f && row>=1) {
        check(extraMin<=8.0f,"thermal approach on normal kettles must not crawl slowly to pause");
        worstFastExtraMin=std::max(worstFastExtraMin,extraMin);
      }
      if(tau<=180.f) {
        worstPeak[row]=std::max(worstPeak[row],overshoot);
        worstHold[row]=std::max(worstHold[row],holdError);
      }
      row++; cases++;
    }
  }
  for(int row=0;row<3;row++) std::printf("target=%d (tau<=180s) worst overshoot=%.3f C, hold error=%.3f C\n",50+row*10,worstPeak[row],worstHold[row]);
  std::printf("tau<=90s rows 2-3 worst extra approach time=+%.1f min\n",worstFastExtraMin);
  check_temperature_steps();
  std::printf("%d thermal approaches passed\n",cases);
}
'''


def harness(beer: str) -> str:
    body = extract_function_body(beer, "void set_heater_state(float setpoint, float temp, float boostTarget)")
    drive = body[body.index("const uint32_t nowMs = millis();"):body.index("#else\n  (void)boostTarget;")]
    functions = {
        "@STOP@": "void setHeaterPosition(bool state) {" + extract_function_body(beer, "void setHeaterPosition(bool state)") + "}",
        "@REGULATOR@": "ActuatorCommandResult set_heater_regulator(double dutyCycle,float maximumTarget=SamSetup.StbVoltage,uint64_t* generation=nullptr) {" + extract_function_body(beer, "inline ActuatorCommandResult set_heater_regulator(") + "}",
        "@THRESHOLDS@": extract_function_body(beer, "inline bool beer_uses_heat_thresholds()"),
        "@LIMIT@": extract_function_body(beer, "inline float beer_heating_limit("),
        "@DRIVE@": drive,
        "@CLASSIC@": body[body.index("(void)boostTarget;"):body.rindex("#endif")],
    }
    result = HARNESS
    for token, value in functions.items():
        result = result.replace(token, value)
    return result


def run(beer: str, header: str, thermal_row: str = "B") -> subprocess.CompletedProcess:
    with tempfile.TemporaryDirectory(prefix="samovar-thermal-approach-") as tmp:
        path = Path(tmp)
        (path / "adaptive_pid.h").write_text(header)
        (path / "test.cpp").write_text(harness(beer))
        subprocess.run(["g++", "-std=c++11", "-O2", "-Wall", "-Wextra", "-Werror", str(path / "test.cpp"), "-o", str(path / "test")], check=True)
        return subprocess.run([str(path / "test"), thermal_row], capture_output=True, text=True)


def main():
    beer = (ROOT / "beer.h").read_text()
    header = (ROOT / "adaptive_pid.h").read_text()
    result = run(beer, header)
    if result.returncode:
        raise SystemExit(result.stderr)
    print(result.stdout, end="")
    mutations = (
        (beer.replace("adaptiveHeaterState.boostAllowed = true;", "", 1), header, "cooling across boost cutoff must restart boost"),
        (beer.replace("if (acceleration_heater && beer_uses_heat_thresholds())", "if (false && beer_uses_heat_thresholds())", 1), header, "fast warming must cut adaptive boost before the measured cutoff"),
        (beer.replace("duty, beer_heating_limit(!useThresholds || fullHeat)", "duty, SamSetup.BVolt", 1), header, "main heater must use the holding limit on the cutoff tick"),
        (beer.replace("set_current_power(beer_heating_limit())", "set_current_power(SamSetup.BVolt)", 1), header, "main heater must use the holding limit on the cutoff tick"),
        (beer, header.replace("HORIZON_DEFAULT_S = 90.0f", "HORIZON_DEFAULT_S = 300.0f", 1), "thermal approach on normal kettles must not crawl slowly to pause"),
        (beer, header.replace("desiredRate = adaptive_pid_clamp(error * 0.80f", "desiredRate = adaptive_pid_clamp(error * 0.25f", 1), "thermal approach on normal kettles must not crawl slowly to pause"),
        (beer, header.replace(" ||\n      state.predictedTemp >= boostTarget - 0.5f * boostCutoff", "", 1), "predicted temp must cut boost before actual error reaches cutoff"),
        (beer, header.replace("const bool holdZone = fabsf(setpoint - temp) <= 0.5f ||\n        (fabsf(setpoint - temp) <= 1.5f && state.filteredRate < 0.15f);", "const bool holdZone = true;", 1), "approach must not accumulate holding power"),
        (beer.replace(": current_power_mode_is(POWER_SLEEP_MODE);", ": false;", 1), header, "confirmed sleep must allow coast measurement"),
    )
    for changed_beer, changed_header, expected in mutations:
        assert changed_beer != beer or changed_header != header, "mutation target missing"
        result = run(changed_beer, changed_header)
        assert result.returncode and "FAIL: " + expected in result.stderr, result.stderr
    print(f"Thermal approach and {len(mutations)} mutation checks passed")
    pause_result = run(beer, header, "P")
    if pause_result.returncode:
        raise SystemExit(pause_result.stderr)
    print("Temperature-pause model:", pause_result.stdout, sep="\n", end="")


if __name__ == "__main__":
    main()
