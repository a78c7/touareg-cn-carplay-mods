// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Exercise the actual embedded UI's state rendering without a vehicle or network.
const assert = require('node:assert/strict');
const vm = require('node:vm');
const html = require('node:fs').readFileSync('src/touareg_netd/web_ui.html','utf8');
const elements = {}, text = {};
function $(id) {
  if (!elements[id]) elements[id]={classList:{toggle(){}},style:{}};
  return elements[id];
}
const context = {$,setTxt(id,value){text[id]=value;}};
vm.runInNewContext(html.slice(html.indexOf('function renderSnapshot('),html.indexOf('let carRequest=')),context);
const render=context.renderSnapshot;
const partial={openingsKnown:true,airOpeningsKnown:false,trunkKnown:true,forgetAlert:''};
render(partial);
assert.equal(text.csOpen,'检查不全');
render({...partial,forgetAlert:'后备箱未关'});
assert.equal(text.csOpen,'有未关');
render({openingsKnown:true,dashValid:true,cabinTempC:22,outsideTempC:20,fuelPct:52});
assert.equal(text.csOpen,'检查不全');
assert.equal(text.csTemp,'-- / --');
assert.equal(text.csFuel,'-- · --');
const good={...partial,airOpeningsKnown:true,dashValid:true,hasCabinSensor:true,hasOutsideSensor:true,
            cabinTempC:0,outsideTempC:-5,fuelPct:0,rangeKm:12,tires:{fl:2.4}};
render(good);
assert.equal(text.csOpen,'全部关好');
assert.equal(text.csTemp,'0.0° / -5°');
assert.equal(text.csFuel,'0% · 12 km');
render({...good,cabinTempC:null,hasOutsideSensor:false});
assert.equal(text.csTemp,'-- / --');
render({...good,dashValid:false});
assert.equal(text.csTire,'--');
assert.equal(text.csTemp,'-- / --');
render(null);
assert.equal(text.csOpen,'状态未知');
assert.equal(text.csFuel,'--');
assert.equal($('carForgetAlert').style.display,'none');
assert.equal(html.split('id="btnDiagDl"').length,2);
assert.match(html,/<section id="p-set"[^>]*>\s*<div class="card diag-row">/);
assert.match(html,/downloadWithPin\('\/api\/diag'/);
console.log('Control panel snapshot / diagnostic entry checks passed');
const settings=html.split('<section id="p-set"')[1].split('</section>')[0];
const sections=['btnDiagDl','otaCard','ctrlAssist','ctrlToggles','ctrlPersonal','advSection'];
for(let i=0;i<sections.length;i++){
  const offset=settings.indexOf('id="'+sections[i]+'"');
  assert.ok(offset>=0 && (!i||offset>settings.indexOf('id="'+sections[i-1]+'"')),sections[i]);
}
assert.equal((html.match(/\bdata-t="(car|dash|set)"/g)||[]).length,3);
assert.match(settings,/<details id="advSection" class="opt-card">[\s\S]*id="btnOtaRollback"/);
assert.match(settings,/<details id="otaManual">[\s\S]*id="otaFile"/);
assert.doesNotMatch(html.split('<header>')[1].split('</header>')[0],/ipTxt|procTxt|odoTxt/);
assert.match(html,/async function downloadWithPin[\s\S]*?'X-Pin':PIN[\s\S]*?redirect:'error'/);
assert.equal(new Set([...html.matchAll(/\bid="([^"]+)"/g)].map(m=>m[1])).size,
             [...html.matchAll(/\bid="([^"]+)"/g)].length,'duplicate id');

// Verify safe-mode / unknown-speed UI lock separation (Tier-1 escape vs Tier-2 maintenance vs Tier-3 settings).
{
  const nodes={}, writeActs=[];
  const mk=id=>{const n={id,style:{},dataset:{},disabled:false,checked:false,textContent:'',className:'',hidden:false};nodes[id]=n;return n;};
  const $s=id=>nodes[id]||mk(id);
  ['btnClearSafe','btnAdvClearSafe','tg_safe_mode','tg_disable','tg_auto_ss_off','tg_turn_360_on','tg_radar_360_on','btnOtaRollback'].forEach(id=>writeActs.push($s(id)));
  const sctx={
    $:$s,S:null,PIN:'123456',busy:false,otaCheckBusy:false,otaAwaitRestart:false,otaOffer:null,
    document:{querySelectorAll(sel){return sel==='.write-act'?writeActs:[];}},
    setTxt(id,v){$s(id).textContent=v;},
    updateOffroadUi(){},updateV23IdleHint(){},updateV23NetStatus(){},
  };
  const hdrCode=html.slice(html.indexOf('function fmtRemain('),html.indexOf('async function postForm('));
  const otaHelperCode=html.slice(html.indexOf('function otaCurrent('),html.indexOf('function otaVersionGuard('));
  const otaCtrlCode=html.slice(html.indexOf('function otaControls('),html.indexOf('function otaShow('));
  vm.runInNewContext(hdrCode+'\n'+otaHelperCode+'\n'+otaCtrlCode,sctx);
  const base={ok:true,version:'v25.4.1',ota_ver:'v25.4.1',speed:-1,telemetry_expected:1,has_ota_backup:1,
    ota_pending:0,ota_restart_required:0,temp_dev_active:1,auto_bcm2:0,safe_mode:{manual:0,hmi:0,cleared_await_reboot:0}};

  // Unknown speed without safe mode: Tier-1 escape controls stay enabled, Tier-2/3 stay locked.
  sctx.updateHeaderStatus(base);
  assert.equal($s('btnClearSafe').disabled,false);
  assert.equal($s('btnAdvClearSafe').disabled,false);
  assert.equal($s('tg_safe_mode').disabled,false);
  assert.equal($s('btnTempDevOn').disabled,false);
  assert.equal($s('btnTempDevOff').disabled,false);
  assert.equal($s('tg_disable').disabled,true);
  assert.equal($s('btnAdvReboot').disabled,true);
  assert.equal($s('btnOtaRollback').disabled,true);
  assert.equal($s('btnOtaCheck').disabled,true);

  // Manual / HMI / cleared_await_reboot safe mode with speed < 0: Tier-1 & Tier-2 unlocked, Tier-3 stays locked.
  for(const sm of [{manual:1},{hmi:1},{cleared_await_reboot:1}]){
    sctx.updateHeaderStatus({...base,safe_mode:{manual:0,hmi:0,cleared_await_reboot:0,...sm}});
    assert.equal($s('spdBadge').textContent,'安全模式 · 未读车速');
    assert.equal($s('btnClearSafe').disabled,false);
    assert.equal($s('btnAdvClearSafe').disabled,false);
    assert.equal($s('tg_safe_mode').disabled,false);
    assert.equal($s('btnTempDevOn').disabled,false);
    assert.equal($s('btnAdvReboot').disabled,false);
    assert.equal($s('btnOtaRollback').disabled,false);
    assert.equal($s('btnOtaCheck').disabled,false);
    assert.equal($s('tg_disable').disabled,true);
    assert.equal($s('safeBanner').style.display,'block');
  }

  // Moving (> 3 km/h) even with safe_mode: ALL controls strictly disabled.
  sctx.updateHeaderStatus({...base,speed:5,safe_mode:{manual:1,hmi:1,cleared_await_reboot:0}});
  for(const id of ['btnClearSafe','btnAdvClearSafe','tg_safe_mode','btnTempDevOn','btnTempDevOff','tg_disable','btnAdvReboot','btnOtaRollback','btnOtaCheck']){
    assert.equal($s(id).disabled,true,id);
  }
}
