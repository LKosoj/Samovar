#!/usr/bin/env python3
"""Проверка доступности ручных команд НБК по фактическому этапу."""
import functools, http.server, json, os, shutil, tempfile, threading
from pathlib import Path
from test_numeric_input_ui_browser import QuietHandler, render_site, run_cli, cleanup

TEST = r'''async page => {
  const base = __BASE__;
  await page.goto(base + '/nbk.htm', {waitUntil:'load'});
  await page.waitForFunction(() => typeof renderTelemetry === 'function');
  const cases = [
    [4000,4001,'O',1,true,false], [4000,4001,'W',1,true,true],
    [4000,4001,'S',1,false,true], [4000,4000,'O',1,false,false],
    [0,4001,'W',1,false,false], [4000,4001,'S',0,true,false]
  ];
  for (const [status,run,type,power,locked,optimal] of cases) {
    const result = await page.evaluate(([status,run,type,power]) => {
      renderTelemetry({SamovarStatusInt:status,WthdrwlStatus:run,PrgType:type,PowerOn:power,
        Status:'',WFtotalMl:0,WFflowRate:0,current_power_volt:0,target_power_volt:0,
        current_power_mode:'',current_power_p:0,bme_temp:0,heap:0,rssi:0,fr_bt:0});
      return {manual:['pmmn','pmpl','Send_speed','Set_speed','SetVoltage','Voltage'].map(id=>document.getElementById(id).disabled), optimal:!document.getElementById('nbkOptimal').disabled};
    }, [status,run,type,power]);
    if (!result.manual.every(v=>v===locked) || result.optimal!==optimal) throw Error(JSON.stringify({status,run,type,power,result}));
  }
  return 'ok';
}'''

def main():
    cli = shutil.which('playwright-cli')
    if not cli: raise RuntimeError('playwright-cli отсутствует')
    with tempfile.TemporaryDirectory(prefix='samovar-nbk-') as name:
        temp=Path(name); site=temp/'site'; render_site(site)
        server=http.server.ThreadingHTTPServer(('127.0.0.1',0),functools.partial(QuietHandler,directory=str(site)))
        thread=threading.Thread(target=server.serve_forever,daemon=True); thread.start()
        session=f'samovar-nbk-{os.getpid()}'
        try:
            config=temp/'playwright.json'; config.write_text(json.dumps({'browser':{'browserName':'chromium','launchOptions':{'chromiumSandbox':False}}}))
            run_cli(cli,session,['open',f'--config={config}'],temp,30)
            run_cli(cli,session,['run-code',TEST.replace('__BASE__',json.dumps(f'http://127.0.0.1:{server.server_port}'))],temp,60)
        finally:
            errors=cleanup(cli,session,server,thread)
            if errors: raise RuntimeError(str(errors))
    print('NBK controls browser contract passed')
if __name__ == '__main__': main()
