// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Exercise the actual embedded UI's state rendering without a vehicle or network.
const assert = require('node:assert/strict');
const vm = require('node:vm');
const html = require('node:fs').readFileSync('src/touareg_netd/web_ui.html','utf8');
const elements = {}, text = {}, warnState = {};
function $(id) {
  if (!elements[id]) elements[id]={classList:{toggle(cls,on){if(cls==='warn')warnState[id]=!!on;}},style:{}};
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
// Oil level & service cards (independent of dashValid, gated strictly by fresh)
render({
  ...good, dashValid:false,
  oilLevel:{fresh:true,status:'fresh',warning:4,level:6,max:8,warn:false,label:'正常 6/8'},
  service:{
    oilChange:{fresh:true,dist:8800,distOverdue:false,unit:'km',days:210,daysOverdue:false},
    inspection:{fresh:true,dist:18800,distOverdue:false,unit:'km',days:365,daysOverdue:false},
  }
});
assert.equal(text.csOil,'正常 6/8');
assert.equal(warnState.csOilBox,false);
assert.equal(text.csSvc,'8800 km · 210天');
assert.equal(text.csSvcSub,'检查 18800 km · 365天');
assert.equal($('csSvcSub').style.display,'block');
assert.equal(warnState.csSvcBox,false);
// Warning & overdue & inspection-only miles fallback
render({
  ...good,
  oilLevel:{fresh:true,status:'fresh',warning:1,level:-1,max:8,warn:true,label:'机油不足'},
  service:{
    oilChange:{fresh:false,dist:-1,distOverdue:false,unit:'',days:-1,daysOverdue:false},
    inspection:{fresh:true,dist:300,distOverdue:true,unit:'mi',days:15,daysOverdue:true},
  }
});
assert.equal(text.csOil,'机油不足');
assert.equal(warnState.csOilBox,true);
assert.equal(text.csSvc,'检查 超300 mi · 超15天');
assert.equal(text.csSvcSub,'');
assert.equal($('csSvcSub').style.display,'none');
assert.equal(warnState.csSvcBox,true);
// Stale oil/service gracefully degrade to --
render({
  ...good,
  oilLevel:{fresh:false,status:'expired',warning:-1,level:-1,max:8,warn:false,label:''},
  service:{oilChange:{fresh:false},inspection:{fresh:false}}
});
assert.equal(text.csOil,'--');
assert.equal(warnState.csOilBox,false);
assert.equal(text.csSvc,'--');
assert.equal(warnState.csSvcBox,false);
render(null);
assert.equal(text.csOpen,'状态未知');
assert.equal(text.csFuel,'--');
assert.equal(text.csOil,'--');
assert.equal(text.csSvc,'--');
assert.equal($('carForgetAlert').style.display,'none');
assert.match(html,/downloadWithPin\('\/api\/car\/shortcut\/check','查车况\.shortcut'/);
assert.match(html,/downloadWithPin\('\/api\/car\/shortcut\/ai','途锐控车\.shortcut'/);
assert.match(html,/downloadWithPin\('\/api\/car\/shortcut\/snapshot','途锐下车查车快照\.shortcut'/);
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
  sctx.updateHeaderStatus({...base,speed:5,has_voice_climate:1,safe_mode:{manual:1,hmi:1,cleared_await_reboot:0}});
  for(const id of ['btnClearSafe','btnAdvClearSafe','tg_safe_mode','btnTempDevOn','btnTempDevOff','tg_disable','btnAdvReboot','btnOtaRollback','btnOtaCheck','btnResetHomekit']){
    assert.equal($s(id).disabled,true,id);
  }

  // HomeKit one-click reset visibility & parked / safe-mode gating.
  sctx.updateHeaderStatus({...base,speed:0,has_voice_climate:0,has_homekit_state:0});
  assert.equal($s('btnResetHomekit').hidden,true);
  assert.equal($s('btnResetHomekit').disabled,true);

  sctx.updateHeaderStatus({...base,speed:0,has_voice_climate:1,has_homekit_state:0});
  assert.equal($s('btnResetHomekit').hidden,false);
  assert.equal($s('btnResetHomekit').disabled,false);

  sctx.updateHeaderStatus({...base,speed:0,has_voice_climate:0,has_homekit_state:1});
  assert.equal($s('btnResetHomekit').hidden,false);
  assert.equal($s('btnResetHomekit').disabled,false);

  sctx.updateHeaderStatus({...base,speed:-1,has_voice_climate:1,safe_mode:{manual:0,hmi:0,cleared_await_reboot:0}});
  assert.equal($s('btnResetHomekit').hidden,false);
  assert.equal($s('btnResetHomekit').disabled,true);

  sctx.updateHeaderStatus({...base,speed:-1,has_voice_climate:1,safe_mode:{manual:1,hmi:0,cleared_await_reboot:0}});
  assert.equal($s('btnResetHomekit').hidden,false);
  assert.equal($s('btnResetHomekit').disabled,false);
}

// Massage 5 modes x 3 intensities & keys_zoom / hide_offroad markup guard.
{
  assert.ok(html.includes('id="tg_keys_zoom"'), 'keys_zoom toggle present');
  assert.ok(html.includes('id="tg_hide_offroad"'), 'hide_offroad toggle present');
  assert.ok(html.includes('id="secMassage"') && html.includes('data-mp="5"') && html.includes('data-mi="3"'), 'massage 5x3 UI present');

  const els = {}, txts = {}, calls = [];
  const makeEl = (attrs={}) => {
    const classes = new Set();
    return {
      style:{},
      classList:{
        toggle(c,on){if(on)classes.add(c);else classes.delete(c);},
        contains(c){return classes.has(c);}
      },
      getAttribute(k){return attrs[k];}
    };
  };
  const progBtns = [1,2,3,4,5].map(p=>makeEl({'data-mp':String(p)}));
  const intenBtns = [1,2,3].map(i=>makeEl({'data-mi':String(i)}));
  const $m = id => (els[id] || (els[id] = makeEl()));
  const mctx = {
    $: $m,
    vis(id,show){$m(id).classList.toggle('hide',!show);},
    onCls(id,yes){$m(id).classList.toggle('on',!!yes);},
    setTxt(id,v){txts[id]=v;},
    carExt(k,v){calls.push([k,v]);},
    document:{
      querySelectorAll(sel){
        if(sel==='#msgProgBar button')return progBtns;
        if(sel==='#msgIntenBar button[data-mi]')return intenBtns;
        return [];
      }
    },
    CAR:{}
  };
  const mStart = html.indexOf("const MSG_PROGS=");
  const mEnd = html.indexOf("let S=null");
  const fnStart = html.indexOf("function fmtMsgBrief(");
  const fnEnd = html.indexOf("function renderCarUi(");
  vm.runInNewContext(html.slice(mStart, mEnd) + "\n" + html.slice(fnStart, fnEnd), mctx);

  // Without massage hardware: section stays hidden.
  mctx.CAR = {hasDrvMassage:false, hasPsgMassage:false};
  mctx.renderMassageUi();
  assert.equal($m('secMassage').classList.contains('hide'), true);

  // With both driver & passenger massage: mode/intensity sends "prog,inten", stop sends "0".
  mctx.CAR = {hasDrvMassage:true, hasPsgMassage:true};
  mctx.renderMassageUi();
  assert.equal($m('secMassage').classList.contains('hide'), false);
  assert.equal($m('msgZoneBar').classList.contains('hide'), false);
  mctx.carSetMassageProg(3);
  assert.deepEqual(calls.pop(), ['drv_massage', '3,2']);
  assert.equal(txts.msgCur, '主驾：舒展 · 2档');
  mctx.setMsgZone('psg');
  mctx.carSetMassageInten(3);
  assert.deepEqual(calls.pop(), ['psg_massage', '1,3']);
  assert.equal(txts.msgCur, '副驾：波浪 · 3档');
  mctx.carStopMassage();
  assert.deepEqual(calls.pop(), ['psg_massage', '0']);
}

// Zero-overhead maintenance countdown card (BC2 hours/km + localStorage thresholds).
{
  assert.ok(html.includes('id="maintCard"') && html.includes('id="btnResetBc2"') && html.includes('confirmResetBc2()'), 'maintCard markup present');
  const store = {}, els = {}, txts = {}, toasts = [];
  const makeEl = () => {
    const classes = new Set();
    return {
      value: '',
      className: '',
      textContent: '',
      style: {},
      classList: {
        toggle(c, on) { if (on) classes.add(c); else classes.delete(c); },
        contains(c) { return classes.has(c); }
      }
    };
  };
  const $b = id => (els[id] || (els[id] = makeEl()));
  const bctx = {
    $: $b,
    vis(id, show) { $b(id).classList.toggle('hide', !show); },
    setTxt(id, v) { txts[id] = v; },
    toast(m) { toasts.push(m); },
    S: null,
    localStorage: {
      getItem(k) { return Object.prototype.hasOwnProperty.call(store, k) ? store[k] : null; },
      setItem(k, v) { store[k] = String(v); },
      removeItem(k) { delete store[k]; }
    }
  };
  const s0 = html.indexOf('function getMaintCfg()');
  const s1 = html.indexOf('async function confirmResetBc2()');
  vm.runInNewContext(html.slice(s0, s1), bctx);

  // Normal range: 100h / 200h, 3500km / 10000km
  bctx.S = {has_cluster_mod: 1, bc2: {min: 6000, dist: 3500.4, spd: 42.5, cons: 9.6, cu: 0}};
  bctx.renderMaintCard(bctx.S);
  assert.equal($b('maintCard').classList.contains('hide'), false);
  assert.equal(txts.mHrVal, '剩 100.0 h');
  assert.equal(txts.mKmVal, '剩 6500 km');
  assert.equal($b('mHrBox').classList.contains('warn'), false);
  assert.equal($b('mKmBox').classList.contains('err'), false);
  assert.equal($b('mBadge').textContent, '复用原车累计');

  // Approaching threshold (<= 15% remaining -> warn)
  bctx.renderMaintCard({has_cluster_mod: 1, bc2: {min: 10800, dist: 5000, spd: 35, cons: 10.1, cu: 0}});
  assert.equal($b('mHrBox').classList.contains('warn'), true);
  assert.equal($b('mBadge').textContent, '临近保养');

  // Overdue (> target -> err)
  bctx.renderMaintCard({has_cluster_mod: 1, bc2: {min: 12300, dist: 10320, spd: 40, cons: 9.2, cu: 0}});
  assert.equal(txts.mHrVal, '已超 5.0 h');
  assert.equal(txts.mKmVal, '已超 320 km');
  assert.equal($b('mHrBox').classList.contains('err'), true);
  assert.equal($b('mKmBox').classList.contains('err'), true);
  assert.equal($b('mBadge').textContent, '已到期建议保养');

  // Custom localStorage thresholds & reset
  $b('mCfgHr').value = '150';
  $b('mCfgKm').value = '8000';
  bctx.saveMaintCfg();
  assert.equal(store.touareg_maint_hr, '150');
  assert.equal(store.touareg_maint_km, '8000');
  assert.equal(txts.mHrVal, '剩 50.0 h');
  bctx.resetMaintCfg();
  assert.equal(store.touareg_maint_hr, undefined);
  assert.equal(txts.mHrVal, '剩 100.0 h');

  // Standalone WiFi without cluster module hides card
  bctx.renderMaintCard({has_cluster_mod: 0, bc2: {min: -1, dist: -1, spd: -1, cons: -1, cu: 0}});
  assert.equal($b('maintCard').classList.contains('hide'), true);
}

// Both editors must agree with dash_tire_card, including auto width and legacy status.
{
  const pc = require('node:fs').readFileSync('tools/configurator/web/index.html','utf8');
  const wheels = ['tprr','tpfl','tprl','tpfr'];
  for (const ui of [html, pc]) {
    assert.doesNotMatch(ui, /data-p(?:reset)?="(?:tpfl,tpfr,tprl,tprr|tiremap)"/);
    const ctx = {};
    const start = ui.indexOf('const tireKeys =');
    vm.runInNewContext(ui.slice(start, ui.indexOf('\n}', start) + 2), ctx);
    for (const side of ['l','r']) {
      const prefix = side === 'l' ? '' : 'r_';
      const layout = (width, height) => ctx.tireLayout(wheels, {
        [prefix+'x']: 50, [prefix+'right']: 50 + width, [prefix+'max_h']: height
      }, side);
      assert.equal(ctx.tireLayout(wheels, {}, side), 'card');
      assert.equal(ctx.tireLayout(['tiremap'], {}, side), 'card');
      assert.equal(ctx.tireLayout(['tiremap'], {[prefix+'max_h']:271}, side), 'fallback');
      assert.equal(ctx.tireLayout(['tiremap'], {[prefix+'max_h']:0}, side), 'fallback');
      assert.equal(ctx.tireLayout(['tiremap'], {[prefix+'x']:50, [prefix+'right']:309}, side), 'fallback');
      assert.equal(ctx.tireLayout(['tiremap'], {[prefix+'x']:50, [prefix+'right']:50, [prefix+'max_h']:272}, side), 'card');
      assert.equal(ctx.tireLayout(['tiremap','oil'], {}, side), 'mixed');
      assert.equal(ctx.tireLayout(['tiremap','oil'], {[prefix+'max_h']:271}, side), 'fallback');
      assert.equal(ctx.tireLayout(['tiremap','oil'], {[prefix+'max_h']:0}, side), 'fallback');
      assert.equal(ctx.tireLayout(['tiremap','oil'], {[prefix+'x']:50, [prefix+'right']:309}, side), 'fallback');
      assert.equal(layout(260, 272), 'card');
      assert.equal(layout(259, 308), 'list');
      assert.equal(layout(295, 271), 'list');
      assert.equal(layout(295, 0), 'list');
      assert.equal(layout(0, 272), 'card');
      assert.equal(layout(-50, 272), 'card');
      for (const list of [['tires'], [...wheels,'rpm'], ['tpfl','tpfl','tpfr','tprr']]) {
        assert.equal(ctx.tireLayout(list, {}, side), '');
      }
    }
  }

  const element = () => ({
    firstChild:{}, classList:{toggle(){}}, children:[],
    set innerHTML(s){this.children=[];},
    append(...items){this.children.push(...items);}, appendChild(child){this.children.push(child);}
  });
  const nodes = {}, toasts = [];
  const phone = {S:{dash:{r_max_h:271}}, L:wheels, R:wheels, lOn:true, rOn:true, curSide:'l',
    $:id=>nodes[id] ||= element(), document:{createElement:element}, toast:m=>toasts.push(m)};
  vm.runInNewContext(html.slice(html.indexOf('const ITEMS=['), html.indexOf('const DM_NAME=')) +
    html.slice(html.indexOf('function sizeTag('), html.indexOf('function resetPin(')), phone);
  vm.runInNewContext(html.slice(html.indexOf('function renderSideTabs('), html.indexOf('async function downloadWithPin(')), phone);
  phone.renderEditor();
  assert.equal(nodes.sizeBadge.textContent, '四轮胎压图');
  phone.curSide = 'r';
  phone.renderEditor();
  assert.equal(nodes.sizeBadge.textContent, '四轮胎压列表');
  assert.match(nodes.sideEnableSub.textContent, /260 × 272/);

  // Select, reorder, enforce the 1-auxiliary limit and deselect without expanding into four tires.
  const chip = name => nodes.poolWrap.children.flatMap(group=>group.children).find(c=>c.textContent===name);
  for (const side of ['l','r']) {
    phone.curSide = side;
    const list = phone[side.toUpperCase()] = ['oil'];
    phone.renderEditor();
    const heading = nodes.poolWrap.children.findIndex(c=>c.textContent==='胎压与越野');
    const pool = nodes.poolWrap.children[heading+1].children;
    assert.match(pool[0].textContent, /前桥均值/);
    assert.equal(pool[1].textContent,'四轮胎压图');
    pool[1].onclick();
    assert.deepEqual(list,['oil','tiremap']);
    assert.match(nodes.sizeBadge.textContent, /^2\/2 项/);
    assert.match(chip('四轮胎压图').className, /used/);
    assert.doesNotMatch(chip('左前胎压').className, /used/);
    // Adding a second auxiliary readout is blocked with a toast (AGENTS.md:23).
    toasts.length = 0;
    chip('转速').onclick();
    assert.deepEqual(list,['oil','tiremap']);
    assert.equal(toasts.length, 1);
    nodes.selList.children[1].children.find(c=>c.textContent==='↑').onclick();
    assert.deepEqual(list,['tiremap','oil']);
    chip('四轮胎压图').onclick();
    assert.deepEqual(list,['oil']);
    // Adding tiremap onto 2+ ordinary items is also blocked.
    chip('转速').onclick();
    assert.deepEqual(list,['oil','rpm']);
    toasts.length = 0;
    chip('四轮胎压图').onclick();
    assert.deepEqual(list,['oil','rpm']);
    assert.equal(toasts.length, 1);
    // Start with the single item, verify <260x272 downgrades to text with no small-card split, add 1 aux, then return.
    chip('转速').onclick();
    chip('机油温度').onclick();
    chip('四轮胎压图').onclick();
    assert.deepEqual(list,['tiremap']);
    assert.equal(nodes.selList.children[0].children[1].textContent,side==='l'?'大图':'降级文字');
    if (side === 'r') {
      assert.match(nodes.sizeBadge.textContent, /降级文字（1 项）/);
      assert.doesNotMatch(nodes.sizeBadge.textContent, /小图|按框缩放|运动条/);
      assert.match(nodes.sideEnableSub.textContent, /260 × 272/);
    }
    chip('机油温度').onclick();
    assert.deepEqual(list,['tiremap','oil']);
    assert.equal(nodes.selList.children[0].children[1].textContent,side==='l'?'大图':'降级文字');
    assert.match(nodes.sizeBadge.textContent, side==='l' ? /^2\/2 项 · 四轮胎压图 \+ 辅助$/ : /^2\/2 项 · 降级文字（2 项）$/);
    assert.doesNotMatch(nodes.sizeBadge.textContent, /小图|按框缩放|运动条/);
    chip('机油温度').onclick();
    // Same-box tires deduplicates to 1 effective row on fallback.
    if (side === 'r') {
      pool[0].onclick();
      assert.deepEqual(list,['tiremap','tires']);
      assert.match(nodes.sizeBadge.textContent, /降级文字（1 项）/);
      pool[0].onclick();
    }
    assert.deepEqual(list,['tiremap']);
    assert.equal(nodes.selList.children[0].children[1].textContent,side==='l'?'大图':'降级文字');
  }
  // Explicit max_h=0 must also downgrade via ?? 308 (no mixed 大图/小图 contradiction).
  phone.S.dash = {max_h: 0};
  phone.curSide = 'l';
  phone.L = ['tiremap'];
  phone.renderEditor();
  assert.equal(nodes.selList.children[0].children[1].textContent, '降级文字');
  assert.match(nodes.sizeBadge.textContent, /降级文字（1 项）/);

  // Legacy duplicate/excess items around tiremap normalize cleanly on load, and 11th+ tiremap preserves first 10 items.
  assert.deepEqual(Array.from(phone.normItems('tiremap,tiremap')), ['tiremap']);
  assert.deepEqual(Array.from(phone.normItems('oil,tiremap,rpm,tiremap')), ['oil','tiremap']);
  assert.deepEqual(Array.from(phone.normItems('tiremap,oil,rpm')), ['tiremap','oil']);
  assert.deepEqual(
    Array.from(phone.normItems('power,torque,g,rpm,speed,oil,coolant,outside,fuel,range,tiremap')),
    ['power','torque','g','rpm','speed','oil','coolant','outside','fuel','range']
  );

  const ctx = {dash:{right:264}, activeTab:'dash', side:'l', simNav:false,
    item:key=>({label:key,sample:'2.5'}), esc:String, plain:String, barKind:()=>''};
  vm.runInNewContext(pc.slice(pc.indexOf('function sizeClass('), pc.indexOf('function renderCockpitMeta(')), ctx);
  const pv = {style:{}, classList:{toggle(){}}, querySelectorAll(){return [];}};
  ctx.pvBox(pv, true, wheels, 'l');
  assert.equal(pv.innerHTML.match(/class="pv-r"/g)?.length, 4);
  ctx.pvBox(pv, true, wheels, 'r');
  assert.match(pv.innerHTML, /<svg/);
  ctx.pvBox(pv, true, ['tiremap'], 'r');
  assert.match(pv.style.cssText, /height:308px/);
  assert.match(pv.innerHTML, /<svg/);
  assert.match(pv.innerHTML, /scale\(1\.0617/);
  // Narrow left box (w=259 < 260) downgrades tiremap to plain text row(s) with no <svg>.
  ctx.pvBox(pv, true, ['tiremap'], 'l');
  assert.match(pv.style.cssText, /height:85px/);
  assert.doesNotMatch(pv.innerHTML, /<svg/);
  assert.equal(pv.innerHTML.match(/class="pv-r"/g)?.length, 1);
  assert.match(pv.innerHTML, /tires/);
  ctx.pvBox(pv, true, ['tiremap','oil'], 'l');
  assert.match(pv.style.cssText, /height:158px/);
  assert.doesNotMatch(pv.innerHTML, /<svg/);
  assert.equal(pv.innerHTML.match(/class="pv-r"/g)?.length, 2);
  assert.match(pv.innerHTML, /tires[\s\S]*oil/);
  // Deduplication on narrow box when tires is already selected in either order.
  for (const pair of [['tiremap','tires'], ['tires','tiremap']]) {
    ctx.pvBox(pv, true, pair, 'l');
    assert.match(pv.style.cssText, /height:85px/);
    assert.doesNotMatch(pv.innerHTML, /<svg/);
    assert.equal(pv.innerHTML.match(/class="pv-r"/g)?.length, 1);
  }
  ctx.pvBox(pv, true, ['oil','tiremap'], 'r');
  assert.match(pv.innerHTML, /oil[\s\S]*<svg/);
  assert.match(pv.style.cssText, /height:308px/);
  assert.match(pv.innerHTML, /scale\(1\.0617/);
  // Explicit max_h=0 downgrades to compact text row; max_h=272 keeps full 86x202 mixed card.
  ctx.dash = {max_h: 0};
  ctx.pvBox(pv, true, ['tiremap'], 'l');
  assert.match(pv.style.cssText, /height:38px/);
  assert.doesNotMatch(pv.innerHTML, /<svg/);
  ctx.dash = {max_h: 272};
  ctx.pvBox(pv, true, ['tiremap','oil'], 'l');
  assert.match(pv.style.cssText, /height:272px/);
  assert.match(pv.innerHTML, /<svg[\s\S]*oil/);
  assert.match(pv.innerHTML, /scale\(1\.0617/);
  ctx.dash = {right:264};
  ctx.simNav = true;
  ctx.pvBox(pv, true, ['oil','tiremap'], 'r');
  assert.match(pv.innerHTML, /class="pv-nav"/);
  ctx.pvBox(pv, true, wheels, 'r');
  assert.match(pv.innerHTML, /class="pv-nav"/);

  // Offline previewer: execute drawDashBox / drawTireCard directly to verify >=260 full card,
  // duplicate tiremap dedup, tpst warning red corner, and 0 < w < 260 downgrade + tires dedup.
  const previewHtml = require('node:fs').readFileSync('tools/preview/index.html', 'utf8');
  const texts = [], fills = [], scales = [];
  const mockCanvas = {
    fillStyle: '', strokeStyle: '', lineWidth: 1, font: '', textAlign: '', textBaseline: '',
    save(){}, restore(){}, translate(){}, beginPath(){}, moveTo(){}, lineTo(){},
    roundRect(){}, rect(){}, stroke(){}, fillRect(){},
    scale(sx, sy){ scales.push([sx, sy]); },
    fill(arg){ fills.push({arg, fillStyle: this.fillStyle}); },
    fillText(t){ texts.push({text: String(t), fillStyle: this.fillStyle}); },
    measureText(s){ return {width: String(s).length * 10}; },
  };
  const prevCtx = {
    Path2D: class Path2D { constructor(d){ this.d = d; } },
    g2d: mockCanvas,
    dashConf: {accent:'#22d3ee', alpha:200, bars:false, tank_l:90},
    dashBoxItems: {left:['tiremap'], right:['oil']},
    rawSnap: {tires:'2.3·2.4', oil:94},
    W: 1920, H: 639,
  };
  const itemsChunk = previewHtml.slice(previewHtml.indexOf('const ITEMS = {'), previewHtml.indexOf('const GEAR_RATIOS ='));
  const tireChunk = previewHtml.slice(previewHtml.indexOf('const tireKeys = ["tpfl"'), previewHtml.indexOf('function createDrawCtx(bus)'));
  const fmtStart = previewHtml.indexOf('function fmtItemVal(k)');
  const fmtEnd = previewHtml.indexOf('\n    const api = {', fmtStart);
  const drawStart = previewHtml.indexOf('drawDashBox(x, y, w, side) {');
  const drawEnd = previewHtml.indexOf('\n      drawCoverBlur(', drawStart);
  const drawSnippet = itemsChunk + '\n' + tireChunk + '\nfunction runDraw(bus, x, y, w, side){\nconst c = g2d;\nconst api = {segBar(){},biBar(){},rangeBar(){}};\n' +
    previewHtml.slice(fmtStart, fmtEnd) + '\nconst o = {' + previewHtml.slice(drawStart, drawEnd) + '};\no.drawDashBox(x, y, w, side);\n}';
  vm.runInNewContext(drawSnippet, prevCtx);
  const mockBus = {ready:{tires:true, oil:true}, tpfl:2.4, tpfr:2.5, tprl:2.3, tprr:2.4, tpst:1, oil:94};
  const resetMock = () => { texts.length = 0; fills.length = 0; scales.length = 0; };

  // Full width (>= 260) standalone + duplicate tiremap: draws exact 86x202 body and tpst red warning.
  for (const list of [['tiremap'], ['tiremap','tiremap']]) {
    resetMock();
    prevCtx.dashBoxItems.left = list;
    prevCtx.runDraw(mockBus, 5, 200, 295, 'left');
    assert.ok(fills.some(f => f.arg instanceof prevCtx.Path2D), 'expected SUV silhouette path');
    assert.ok(scales.some(([sx, sy]) => Math.abs(sx - 43/40.5) < 1e-6 && Math.abs(sy - 202/206) < 1e-6));
    assert.ok(texts.some(t => t.text === '2.4' && t.fillStyle === '#ff534d'), 'tpst bit 0 must color FL red');
  }
  // Mixed mode (w=295): draws SUV body + oil text.
  resetMock();
  prevCtx.dashBoxItems.left = ['tiremap', 'oil'];
  prevCtx.runDraw(mockBus, 5, 200, 295, 'left');
  assert.ok(fills.some(f => f.arg instanceof prevCtx.Path2D));
  assert.ok(texts.some(t => t.text === '机油温度'));
  // Auto width (w <= 0) behaves as default 295 px full card.
  resetMock();
  prevCtx.dashBoxItems.left = ['tiremap'];
  prevCtx.runDraw(mockBus, 5, 200, 0, 'left');
  assert.ok(fills.some(f => f.arg instanceof prevCtx.Path2D));
  // Narrow box (0 < w < 260): downgrades tiremap to tires text row (deduped) without drawing SUV silhouette.
  for (const [list, wantLabels] of [
    [['tiremap'], ['四轮胎压']],
    [['tiremap', 'oil'], ['四轮胎压', '机油温度']],
    [['tiremap', 'tires'], ['四轮胎压']],
    [['tires', 'tiremap'], ['四轮胎压']],
    [['tpfl', 'tpfr', 'tprl', 'tprr'], ['左前胎压', '右前胎压', '左后胎压', '右后胎压']],
  ]) {
    resetMock();
    prevCtx.dashBoxItems.left = list;
    prevCtx.runDraw(mockBus, 5, 200, 200, 'left');
    assert.ok(!fills.some(f => f.arg instanceof prevCtx.Path2D), 'narrow box must not draw shrunk silhouette');
    const labels = texts.map(t => t.text).filter(t => ['四轮胎压','机油温度','左前胎压','右前胎压','左后胎压','右后胎压'].includes(t));
    assert.deepEqual(labels, wantLabels);
  }

  vm.runInNewContext(pc.slice(pc.indexOf('function applyDashPreset('), pc.indexOf('const NAMES =')), ctx);
  for (const side of ['l','r']) {
    ctx.side = side;
    for (const [,preset] of pc.matchAll(/data-preset="([^"]*)"/g)) {
      ctx.dash = {show:false, r_show:false};
      ctx.applyDashPreset(preset);
      assert.equal(ctx.dash.show, side === 'l' && !!preset);
      assert.equal(ctx.dash.r_show, side === 'r' && !!preset);
      assert.equal((side === 'l' ? ctx.dash.items : ctx.dash.r_items).join(','), preset);
      ctx.applyDashPreset('');
      assert.equal(ctx.dash.show, side === 'l' && !!preset);
      assert.equal(ctx.dash.r_show, side === 'r' && !!preset);
    }
  }
}

// HomeKit reset button & audio_bap_off toggle markup guard.
{
  assert.ok(html.includes('id="btnResetHomekit"') && html.includes('confirmResetHomekit()'), 'btnResetHomekit present');
  assert.ok(html.includes('id="tg_audio_bap_off"') && html.includes("doToggle('audio_bap_off'"), 'tg_audio_bap_off present');
}

// Wired CarLife cluster mirror 8080 settings UI guard.
{
  assert.ok(html.includes('id="ctrlCarLife"') && html.includes('id="tg_carlife_mirror"') && html.includes('id="carlife_crop"'), 'CarLife mirror settings UI present');
  assert.ok(html.includes('VWClusterNav_v6.jar') && html.includes('300,154 · 1320×485'), 'CarLife mirror dependency & default size notice present');
}

// Stripped experimental flash switches must stay absent from public UI.
{
  for (const sym of ['tg_flash_ab', 'tg_flash_low', 'tg_dash_overlay_opt', "doToggle('flash_ab'", "doToggle('flash_low'", "doToggle('dash_overlay_opt'"]) {
    assert.ok(!html.includes(sym), 'stripped control leaked into web_ui.html: ' + sym);
  }
  // Narrow-screen overflow guards: minmax(0,1fr) grids, <=390px .t-box/.t-ctl compaction, >=393px unchanged, row wraps.
  for (const sel of ['.side-bar', '.b-kv', '.b-whl', '.b-flags']) {
    assert.match(html, new RegExp(sel.replace('.', '\\.') + '\\{[^}]*repeat\\(2,minmax\\(0,1fr\\)\\)'), sel + ' uses minmax(0,1fr)');
  }
  assert.match(html, /\.t-ctl button\{flex:0 0 40px;/, '>=393px .t-ctl button remains 40px');
  assert.match(html, /@media\(max-width:390px\)\{[\s\S]*#p-car \.card\{padding:10px\}[\s\S]*\.t-box\{padding:8px 5px\}[\s\S]*\.t-ctl\{gap:4px\}[\s\S]*\.t-ctl button\{flex:0 0 34px;/);
  assert.match(html, /#p-set \.adv-sub \.row,#ctrlCarLife \.row,#p-dash \.row\{flex-wrap:wrap\}/);
  assert.match(html, /btnThemeReset[\s\S]*setTimeout\(loadV23ThemeStatus,1500\)/, 'btnThemeReset waits past 1000ms debounce');
}

// Theme upload must report what the cluster renderer did, not just that the file arrived.
(async()=>{
  const from=html.indexOf('function themeSyntaxError('),to=html.indexOf("$('btnThemeLive').onclick");
  const run=async(code,statuses,reply={ok:true,msg:'已写入'},endpoint='/api/theme/live')=>{
    const el={v23ThemeFile:{files:[{size:code.length,text:async()=>code}]},v23ThemeMsg:{style:{}},tg_v23_mode:{}};
    const calls=[];let i=0;
    const ctx={busy:false,S:null,PIN:'',$:id=>el[id],toast(){},updateHeaderStatus(){},loadStatus(){},loadV23ThemeStatus(){},
      setTimeout:f=>f(),fetch:async u=>{calls.push(u);
        if(u==='/api/theme/status'){
          const entry=statuses[Math.min(i++,statuses.length-1)];
          if(entry===null)return {ok:false,status:503,json:async()=>({ok:false})};
          return {ok:true,status:200,json:async()=>entry};
        }
        return {ok:true,status:200,json:async()=>reply};}};
    vm.runInNewContext(html.slice(from,to),ctx);
    await ctx.uploadV23Theme(endpoint,endpoint==='/api/theme/save'?'固化保存':'试跑');
    assert.equal(ctx.busy,false);
    const statusPolls=calls.filter(u=>u==='/api/theme/status').length;
    return {text:el.v23ThemeMsg.textContent,color:el.v23ThemeMsg.style.color,uploaded:calls.includes(endpoint),statusPolls};
  };
  const old={load_id:'9-1',source:'saved_user',theme_name:'旧皮肤'},good='const THEME={name:"a"};function render(){}';
  let r=await run('const THEME={name:;',[old]);
  assert.ok(!r.uploaded&&/语法错误，没有上传/.test(r.text)&&r.color==='var(--err)');
  r=await run(good,[old,old,{load_id:'9-2',source:'live_ram',theme_name:'新皮肤'}]);
  assert.ok(r.text.includes('新皮肤')&&r.color==='var(--ok)');
  r=await run(good,[old,{load_id:'9-2',source:'live_ram',fallback:true,error:'render 未定义'}]);
  assert.ok(r.text.includes('render 未定义')&&r.color==='var(--err)');
  r=await run(good,[old]);
  assert.ok(/还没有加载/.test(r.text)&&r.color==='var(--warn)','stale status is not success');
  r=await run(good,[{mode:'v22_classic'}]);
  assert.ok(/还没有加载/.test(r.text)&&r.color==='var(--warn)');
  r=await run(good,[old],{ok:true,v23_mode_off:true,msg:'尚未开启'});
  assert.ok(r.text==='尚未开启'&&r.color==='var(--warn)');
  // before===null (transient 503 before upload) + stale load_id MUST NOT false-succeed
  r=await run(good,[null,{load_id:'9-1',source:'live_ram',theme_name:'旧皮肤'}]);
  assert.ok(/还没有加载/.test(r.text)&&r.color==='var(--warn)','before===null must not accept stale status');
  // before===null + observed load_id change during polling -> valid success
  r=await run(good,[null,{load_id:'9-1',source:'live_ram',theme_name:'旧皮肤'},{load_id:'9-2',source:'live_ram',theme_name:'新热皮肤'}]);
  assert.ok(r.text.includes('新热皮肤')&&r.color==='var(--ok)','before===null succeeds after observing load_id change');
  // Exact source matching: /api/theme/live rejects saved_user, /api/theme/save rejects live_ram and accepts saved_user
  r=await run(good,[old,{load_id:'9-2',source:'saved_user',theme_name:'旧固化'}],{ok:true,msg:'已写入'},'/api/theme/live');
  assert.ok(/还没有加载/.test(r.text)&&r.color==='var(--warn)','/api/theme/live rejects saved_user');
  r=await run(good,[old,{load_id:'9-2',source:'live_ram',theme_name:'旧试跑'}],{ok:true,msg:'已写入'},'/api/theme/save');
  assert.ok(/还没有加载/.test(r.text)&&r.color==='var(--warn)','/api/theme/save rejects live_ram');
  r=await run(good,[old,{load_id:'9-2',source:'saved_user',theme_name:'新固化'}],{ok:true,msg:'已写入'},'/api/theme/save');
  assert.ok(r.text.includes('新固化')&&r.color==='var(--ok)','/api/theme/save accepts saved_user');
  // auto_enabled_v23:true extends poll budget (24 polls) and preserves server j.msg on timeout
  const slowStatuses=[{mode:'v22_classic'},...Array(14).fill({mode:'v22_classic'}),{load_id:'42-1',source:'saved_user',theme_name:'冷启新皮肤'}];
  r=await run(good,slowStatuses,{ok:true,auto_enabled_v23:true,msg:'已自动开启 v23，点软重启即可生效'},'/api/theme/save');
  assert.ok(r.text.includes('冷启新皮肤')&&r.color==='var(--ok)'&&r.statusPolls===16,'auto_enabled_v23 polls past 8 tries');
  r=await run(good,[{mode:'v22_classic'}],{ok:true,auto_enabled_v23:true,msg:'皮肤已固化保存，并已自动开启 v23 皮肤引擎，点软重启即可生效'},'/api/theme/save');
  assert.ok(r.text==='皮肤已固化保存，并已自动开启 v23 皮肤引擎，点软重启即可生效'&&r.color==='var(--warn)'&&r.statusPolls===25,'auto_enabled_v23 timeout preserves server msg');
  assert.ok(!html.includes('重设网页口令'));
})().catch(e=>{console.error(e);process.exitCode=1;});
