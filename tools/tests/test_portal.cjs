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
