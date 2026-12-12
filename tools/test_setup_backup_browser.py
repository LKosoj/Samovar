#!/usr/bin/env python3
"""Проверяет резервную копию настроек в браузере на реальных функциях страницы."""
import json
import os
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = (root / 'data_raw/setup.htm').read_text(encoding='utf-8')
if os.environ.get('TEST_BACKUP_MUTATION'):
    source = source.replace("value = option ? (option.dataset.address || option.textContent).slice(0, 16) : '';", "value = element.value;")
script = source[source.index('    var sensorFields'):source.index('    function rescanSensors')]
code = r'''async page => {
  await page.setContent(`<form id="setupform"><select name="SteamAddr"><option value="-1">NONE</option><option value="0">280000000000000a</option><option value="1" selected>280000000000000b</option><option value="2">280000000000000c</option></select><select name="PipeAddr"><option value="-1">NONE</option><option value="0" selected>280000000000000a</option><option value="1">280000000000000b</option></select><input type="text" name="StepperStepMl" value="100"><input type="text" name="Other" value="1"><input type="text" name="Missing" value="x"><select name="BeerBrewOrder"><option value="0" selected>one</option><option value="1">two</option></select><select id="mode"><option value="0">x</option></select></form><span id="waterTempLabel"></span>`);
  await page.evaluate(() => { window.setupNumericSchema = []; window.SamovarApp = {showRequestError:()=>{}}; });
  await page.addScriptTag({content: __SCRIPT__});
  const result = await page.evaluate(() => {
    const form = document.querySelector('form');
    const backup = JSON.parse(form.serialize());
    document.querySelector('[name=SteamAddr]').innerHTML = '<option value="-1">NONE</option><option value="0">280000000000000b</option><option value="1">280000000000000c</option>';
    document.querySelector('[name=PipeAddr]').innerHTML = '<option value="-1" selected>NONE</option><option value="0">280000000000000b</option>';
    backup.Other = '2'; delete backup.Missing;
    const report = mapJson(backup);
    const after = [document.querySelector('[name=SteamAddr]').value, document.querySelector('[name=PipeAddr]').value, document.querySelector('[name=StepperStepMl]').value, document.querySelector('[name=Other]').value];
    const legacy = mapJson({SteamAddr:'1', Other:'3', BeerBrewOrder:'wrong'});
    return {backup, report, after, legacy, order:document.querySelector('[name=BeerBrewOrder]').value, final:document.querySelector('[name=SteamAddr]').value};
  });
  if (result.backup.SteamAddr !== '280000000000000b' || result.backup.PipeAddr !== '280000000000000a') throw Error('export must contain sensor addresses');
  if (JSON.stringify(result.after) !== JSON.stringify(['0','-1','100','2'])) throw Error('address mapping or preserved calibration is wrong: '+JSON.stringify(result));
  if (!result.report.skipped.some(x=>x.startsWith('PipeAddr')) || !result.report.skipped.includes('StepperStepMl') || !result.report.absent.includes('Missing') || !result.report.changed.includes('Other')) throw Error('incomplete import report: '+JSON.stringify(result.report));
  if (result.order !== '0' || !result.legacy.skipped.some(x=>x.startsWith('BeerBrewOrder'))) throw Error('invalid select must be skipped');
  if (result.final !== '0' || !result.legacy.skipped.some(x=>x.startsWith('SteamAddr'))) throw Error('legacy sensor number must be skipped');
}'''.replace('__SCRIPT__', json.dumps(script))
with tempfile.TemporaryDirectory() as tmp:
    session = 'setup-backup-' + str(os.getpid())
    def run(*args):
        p = subprocess.run(['playwright-cli', '-s='+session, *args], cwd=tmp, text=True, capture_output=True)
        if p.returncode or '### Error' in p.stdout:
            raise RuntimeError(p.stdout + p.stderr)
    try:
        config = Path(tmp) / 'config.json'
        config.write_text(json.dumps({'browser': {'browserName': 'chromium', 'launchOptions': {'chromiumSandbox': False}}}))
        run('open', '--config=' + str(config))
        run('run-code', code)
    finally:
        subprocess.run(['playwright-cli', '-s='+session, 'close'], cwd=tmp, capture_output=True)
print('setup backup browser passed')
