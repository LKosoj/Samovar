#!/usr/bin/env python3
import re
import sys
from pathlib import Path

from smoke_helpers import extract_function_body, require_ordered_tokens


ROOT = Path(__file__).resolve().parents[1]
WEB = ROOT / "WebServer.ino"
SAMOVAR = ROOT / "Samovar.ino"
errors: list[str] = []


def read_file(path: Path) -> str:
    if not path.exists():
        errors.append(f"missing file: {path.relative_to(ROOT)}")
        return ""
    return path.read_text(encoding="utf-8", errors="ignore")


def body(source: str, signature: str, *, last: bool = False) -> str:
    try:
        if last:
            offset = source.rfind(signature)
            if offset < 0:
                raise ValueError(f"function not found: {signature}")
            return extract_function_body(source[offset:], signature)
        return extract_function_body(source, signature)
    except ValueError as error:
        errors.append(str(error))
        return ""


web_text = read_file(WEB)
samovar_text = read_file(SAMOVAR)
handle_save = body(web_text, "void handleSave(AsyncWebServerRequest *request)")
queue = body(web_text, "static OperationError queue_profile_operation(")
commit = body(samovar_text, "static OperationError commit_profile_operation()", last=True)
process = body(samovar_text, "static void process_profile_operation()", last=True)
loop = body(samovar_text, "void loop()")
setup_processor = body(web_text, "String setupKeyProcessor(const String &var)")
parse_long = body(web_text, "static bool parse_save_long_arg")
apply_float = body(web_text, "static bool apply_save_float_arg")
save_allowlist = body(web_text, "static bool save_param_name_allowed")

if handle_save:
    require_ordered_tokens(
        "handleSave validates and stages before one compound queue",
        handle_save,
        [
            "for (size_t index = 0; index < request->params(); index++)",
            "save_param_name_allowed(param->name())",
            "request_param_count(request, param->name().c_str()) != 1",
            "const SAMOVAR_MODE sourceMode = Samovar_Mode;",
            "SetupEEPROM staged = SamSetup;",
            "uint8_t sensorResetMask = 0;",
            "for (const SaveU16Field &f : kSaveU16Fields)",
            "apply_save_u16_arg(request, f.name, staged.*f.member, f.minValue, f.maxValue)",
            "for (const SaveFloatField &f : kSaveFloatFields)",
            "apply_save_float_arg(request, f.name, staged.*f.member, f.minValue, f.maxValue)",
            "for (const SaveU8Field &f : kSaveU8Fields)",
            "apply_save_u8_arg(request, f.name, staged.*f.member, f.minValue, f.maxValue)",
            "for (const SaveDsAddrField &f : kSaveDsAddrFields)",
            "apply_save_ds_addr_arg(request, f.name, dsSnapshot, staged.*f.member, f.resetBit, sensorResetMask)",
            "const bool hasSwitchMode = modeRequested",
            "if (hasSwitchMode && PowerOn)",
            "409",
            "operation_error_code(OPERATION_ERROR_PROCESS_ACTIVE)",
            "return;",
            "prepare_program_for_mode(",
            "prepare_default_program_for_mode(",
            "queue_profile_operation(",
            "send_operation_accepted(request, operationId);",
        ],
        errors,
    )
    # Координатор прямо запретил реализовывать отбой смены режима при работающем
    # нагреве через requireProgramIdle - это отдельный, самостоятельный guard 409
    # ДО постановки операции в очередь, а не переиспользование чужого параметра.
    switch_mode_guard_start = handle_save.find("if (hasSwitchMode && PowerOn)")
    switch_mode_guard_end = handle_save.find("}", switch_mode_guard_start)
    switch_mode_guard = (
        handle_save[switch_mode_guard_start:switch_mode_guard_end]
        if switch_mode_guard_start >= 0 and switch_mode_guard_end >= 0
        else ""
    )
    if "requireProgramIdle" in switch_mode_guard:
        errors.append(
            "hasSwitchMode/PowerOn guard must not reuse requireProgramIdle"
        )
    # handleSave больше не содержит построчных вызовов apply_save_*_arg с
    # литеральными именами полей — они теперь берутся из общих таблиц
    # (kSaveU16Fields и т.д.), которые save_param_name_allowed тоже читает.
    # Здесь фиксируем, что конкретные поля из плана П9 действительно попали
    # в свои таблицы с ожидаемыми границами (иначе staging для них молча
    # исчезнет при рефакторинге, а generic-цикл этого не покажет).
    field_initializers = {
        "SteamDelay": '{"SteamDelay", &SetupEEPROM::SteamDelay, 0, 65535}',
        "SetPipeTemp": '{"SetPipeTemp", &SetupEEPROM::SetPipeTemp, 0.0f, 150.0f}',
        "ACPAddr": '{"ACPAddr", &SetupEEPROM::ACPAdress, PROFILE_SENSOR_RESET_ACP}',
        "PackDens": '{"PackDens", &SetupEEPROM::PackDens, 0, 100}',
    }
    for field_name, initializer in field_initializers.items():
        if initializer not in web_text:
            errors.append(f"save field table missing initializer for {field_name}: {initializer}")
    require_ordered_tokens(
        "explicit WProgram is validated before publication",
        handle_save,
        [
            'wProgramCount == 1 ? get_request_param(request, "WProgram") : nullptr',
            "wProgramCount == 1 && (!wProgramParam || wProgramParam->isFile())",
            "prepare_program_for_mode(",
            "wProgramParam->value(),",
            "programDraft);",
            "if (!result.ok())",
            "programDraftPtr = &programDraft;",
            "wProgramCount == 1,",
        ],
        errors,
    )
    if re.search(r"\bSamSetup\.[A-Za-z_][A-Za-z0-9_]*\s*=", handle_save):
        errors.append("handleSave mutates SamSetup before loop owner commit")
    for forbidden in (
        ".toInt()",
        ".toFloat()",
        "beginResponse(301",
        "queue_pending_setup_save",
        "PendingSetupSave",
        "pending_program_str",
    ):
        if forbidden in handle_save:
            errors.append(f"handleSave contains obsolete/unsafe token: {forbidden}")

if queue:
    require_ordered_tokens(
        "queue_profile_operation atomically reserves and publishes POD",
        queue,
        [
            "PendingCommandLockGuard guard(0);",
            "profile_operation_phase_load() != PROFILE_OPERATION_EMPTY",
            "mode_switch_in_progress()",
            "requireProgramIdle && program_update_session_active()",
            "operation_store_reserve_locked(",
            "reset_profile_operation_slot();",
            "if (settings)",
            "active_profile_operation.id = reservedId;",
            "active_profile_operation.programAction = programAction;",
            "profile_operation_phase_store(PROFILE_OPERATION_QUEUED);",
            "operationId = reservedId;",
        ],
        errors,
    )
    for token in (
        "kind == OPERATION_KIND_SAVE && metadataFlags != 0",
        "kind == OPERATION_KIND_PROGRAM",
        "settings || sensorResetMask != 0 || modeChange",
    ):
        if token not in queue:
            errors.append(f"queue_profile_operation missing invalid-combination guard: {token}")

if commit:
    require_ordered_tokens(
        "profile commit persists before publishing owner state",
        commit,
        [
            # Для НБК в NVS уходит профиль вместе с программой (nbkProgramProfile),
            # для остальных режимов - сами настройки операции.
            "persistNbkProgram ? nbkProgramProfile : active_profile_operation.settings;",
            "save_profile_nvs(settingsToSave)",
            "if (persistResult != PERSIST_OK)",
            "SamSetup = persistNbkProgram",
            ": active_profile_operation.settings;",
            "program_commit(active_profile_operation.program);",
            "apply_setup_sensor_fields(active_profile_operation.sensorResetMask);",
            "if (hasSettings) apply_config_runtime();",
        ],
        errors,
    )
    # Правка только программы НБК (без настроек): тот же порядок - сначала NVS,
    # при отказе выход, и лишь потом публикация в SamSetup.
    require_ordered_tokens(
        "nbk program commit persists before publishing owner state",
        commit,
        [
            "if (persistNbkProgram && !hasSettings) {",
            "save_profile_nvs(nbkProgramProfile)",
            "if (persistResult != PERSIST_OK)",
            "return OPERATION_ERROR_PROFILE_PERSIST_FAILED;",
            "SamSetup = nbkProgramProfile;",
        ],
        errors,
    )

if process:
    require_ordered_tokens(
        "loop owner lifecycle",
        process,
        [
            "operation_store_mark_running_locked(",
            "PROFILE_OPERATION_RUNNING",
            "PROFILE_OPERATION_REQUIRE_PROGRAM_IDLE",
            "OPERATION_ERROR_CANCELLED",
            "switch_samovar_mode(",
            "set_profile_operation_terminal(",
            "publish_profile_operation_terminal();",
        ],
        errors,
    )
    if "ProfileOperationSlot" in process:
        errors.append("process_profile_operation copies the compound DTO to loop stack")

if loop and loop.count("process_profile_operation();") != 1:
    errors.append("loop must call process_profile_operation exactly once")

if save_allowlist:
    # save_param_name_allowed больше не хардкодит литералы name == "...": оно перебирает
    # те же таблицы, что применяет handleSave. Проверяем, что оно действительно читает
    # каждую таблицу/массив имён, и что старой захардкоженной цепочки сравнений нет.
    for source in (
        "kSaveU16Fields", "kSaveFloatFields", "kSaveU8Fields", "kSaveCheckboxFields",
        "kSaveBool01Fields", "kSaveColorFields", "kSaveDsAddrFields",
        "kSaveMiscStringNames", "kSaveSpecialNames",
    ):
        if source not in save_allowlist:
            errors.append(f"save allowlist does not consult {source}")
    if re.search(r'name\s*==\s*"', save_allowlist):
        errors.append("save allowlist still hardcodes a literal name == \"...\" comparison")
    for name, table in (
        ("fullsetup", "kSaveSpecialNames"),
        ("mode", "kSaveSpecialNames"),
        ("WProgram", "kSaveSpecialNames"),
        ("SteamDelay", "kSaveU16Fields"),
        ("PackDens", "kSaveU8Fields"),
    ):
        table_match = re.search(rf"{table}\[\]\s*=\s*\{{(.*?)\}};", web_text, re.S)
        if not table_match or f'"{name}"' not in table_match.group(1):
            errors.append(f"save allowlist source {table} missing {name}")

if parse_long:
    require_ordered_tokens(
        "parse_save_long_arg",
        parse_long,
        [
            "request_param_count(request, name) != 1",
            "parse_bounded_long",
            "send_save_parse_error(request, name, result.error);",
            "return false;",
        ],
        errors,
    )

# [T35 п.4в] Для полей-float разбор переехал из parse_save_float_arg (удалена, осталась
# без вызывающих) в apply_save_float_arg. Ключевое отличие, ради которого делался T35:
# она НЕ отвечает клиенту сама - иначе handleSave снова обрывался бы на первом же плохом
# поле вместо того, чтобы назвать пользователю все сразу. Поэтому здесь не только
# порядок токенов, но и прямой запрет на отправку ответа изнутри.
if apply_float:
    require_ordered_tokens(
        "apply_save_float_arg",
        apply_float,
        [
            "parse_bounded_float",
            "if (!result.ok()) return false;",
            "target = value;",
        ],
        errors,
    )
    if "send_save_parse_error" in apply_float:
        errors.append(
            "apply_save_float_arg отвечает клиенту сама: handleSave снова оборвётся на "
            "первом плохом поле и не назовёт остальные")

if setup_processor:
    if re.search(r"\bSamSetup\.[A-Za-z_][A-Za-z0-9_]*\s*=(?!=)", setup_processor):
        errors.append("setupKeyProcessor mutates a SamSetup field directly")
    if re.search(r"\bSamSetup\.\*[A-Za-z0-9_.]+\s*=(?!=)", setup_processor):
        errors.append("setupKeyProcessor mutates a SamSetup field via member pointer")
    for field in ("SetPipeTemp", "SetWaterTemp", "SetTankTemp", "SetACPTemp"):
        initializer = f'{{"{field}", &SetupEEPROM::{field}}}'
        if initializer not in web_text:
            errors.append(f"setupKeyProcessor nan-safe table missing initializer for {field}: {initializer}")

if errors:
    print("handleSave staging smoke failed:")
    for error in errors:
        print(f" - {error}")
    sys.exit(1)

print("handleSave staging smoke passed")
