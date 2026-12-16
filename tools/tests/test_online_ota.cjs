// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
// Exercise the production browser code against the release generator. No network or vehicle.
const assert=require('node:assert/strict');
const crypto=require('node:crypto');
const vm=require('node:vm');
const {execFileSync}=require('node:child_process');
const html=require('node:fs').readFileSync('src/touareg_netd/web_ui.html','utf8');
const code=html.slice(html.indexOf('/* OTA: external'),html.indexOf("$('btnOtaRollback').onclick="));
const digest=b=>crypto.createHash('sha256').update(b).digest('hex');
const payload=Buffer.alloc(8192,77);
const manifest=JSON.parse(execFileSync('python3',['-B','-c',[
  "import runpy,json,sys",
  "m=runpy.run_path('.github/scripts/update_ota_channels.py')",
  "def release(tag):",
  " names=['touareg-ota-'+p+tag+'.tar' for p in ('','plus-')]",
  " assets=[dict(name=n,size=int(sys.argv[2]),state='uploaded',digest='sha256:'+sys.argv[1],browser_download_url='https://github.com/'+m['DEFAULT_REPO']+'/releases/download/'+tag+'/'+n) for n in names]",
  " return dict(tag_name=tag,prerelease='-' in tag,draft=False,assets=assets,body='- Hello')",
  "print(json.dumps(m['compute_channels']([release('v25.4'),release('v25.5-beta10')])))"
].join('\n'),digest(payload),String(payload.length)]));
const fresh=()=>JSON.parse(JSON.stringify(manifest));
const status={ok:true,version:'v25.3',ota_ver:'v25.3',ota_protocol:2,ota_components:['cl_render','touareg_netd'],speed:0,telemetry_expected:1};
const voice={...status,ota_components:manifest.stable.plus.files,ota_voice_current:0};
function fixture(options={}){
  const nodes={},calls=[];
  const $=id=>nodes[id]||(nodes[id]={dataset:{},files:[]});
  const car=options.car||status;
  let n=0;
  const ctx={$,S:car,PIN:'local-secret',busy:false,TextDecoder,AbortController,URL,
    setTimeout:options.timer||setTimeout,clearTimeout,confirm:()=>options.confirm!==false,fmtSz:String,
    setTxt(id,v){$(id).textContent=v;},updateHeaderStatus(j){ctx.otaLoaded(j);ctx.otaControls(j);},
    resetPin(){ctx.PIN='';},loadStatus(){},async fetch(url,init){
      calls.push({url,init});
      const json=(data,status=200)=>({ok:status===200,status,async json(){return data;}});
      if(url==='/api/status')return json(++n===3&&options.after?options.after:car);
      if(url==='/api/ota/plan')return json(options.plan||{ok:true,package:init.headers['X-OTA-Package']});
      if(url==='/api/ota/upload'){
        if(options.drop)throw new TypeError('network error');
        return options.denied?json({need_pin:true},401):json({ok:true});
      }
      if(!url.startsWith('https://'))throw Error(url);
      if(options.hook){
        const response=await options.hook(url,init);
        if(response)return response;
      }
      if(options.offline||(options.fallback&&url.startsWith('https://raw.')))throw new TypeError('offline');
      if(url.includes('/tools/VERSION'))return {ok:true,url,headers:{get(){return '6';}},arrayBuffer:async()=>Buffer.from('v99.9\n')};
      const isJson=url.split('?')[0].endsWith('.json');
      const data=isJson?Buffer.from(JSON.stringify(options.data||manifest)):options.payload||payload;
      const response={ok:true,url,headers:{get(){return String(data.length);}},async arrayBuffer(){return data;}};
      if(!isJson&&options.redirect)response.redirected=true;
      return response;
    }};
  vm.runInNewContext(code,ctx);
  return {ctx,$,calls,check:()=>$('btnOtaCheck').onclick(),install:()=>$('btnOtaInstall').onclick(),
    uploads:()=>calls.filter(x=>x.url==='/api/ota/upload')};
}
async function main(){
  const {ctx}=fixture();
  for(const n of [0,1,55,56,63,64,65,1000,2**16]){
    const data=Buffer.alloc(n,157);
    assert.equal(ctx.otaSHA256(data),digest(data));
  }
  for(const [a,b] of [['v25.3','v25.3-beta9'],['v25.10','v25.9'],['v25.3.1','v25.3'],['v26.0-rc10','v26.0-rc2'],['v26.0-beta.10','v26.0-beta2'],['v26.0-rc','v26.0-beta99']]){
    assert.equal(ctx.otaCompare(a,b),1);assert.equal(ctx.otaCompare(b,a),-1);
  }
  assert.equal(ctx.otaCompare('v25.4','v25.4.0'),0);
  assert.throws(()=>ctx.otaVersion('v25'));
  for(const invalid of ['v1234567','v25.4-hotfix2','latest','v25.0?','v25.4/../x','v25.4\n'])assert.throws(()=>ctx.otaVersion(invalid));
  const pick=(car=status,channel='stable',data=fresh())=>ctx.otaSelect(data,car,channel);
  assert.equal(pick().tag,'v25.4');
  assert.equal(pick(voice).kind,'plus');
  assert.equal(pick({...voice,ota_components:['touareg_netd','vw_homekit']}).kind,'base');
  assert.equal(pick(status,'beta').tag,'v25.5-beta10');
  const noBeta=fresh();noBeta.beta.has_newer=false;
  assert.equal(pick(status,'beta',noBeta).tag,'v25.4');
  assert.match(pick({...status,ota_ver:'v26.0'}).reason,/降级/);
  assert.ok(pick({...voice,ota_ver:'v25.4'}).addVoice);
  assert.match(pick({...voice,ota_ver:'v25.4',ota_voice_current:1}).reason,/无需/);
  assert.match(pick({...status,ota_ver:'v25.4'}).reason,/无需/);
  for(const mutate of [
    m=>m.schema=1,m=>m.repo='other',m=>m.stable.version='v26.0-rc',m=>m.stable.package='plus',
    m=>m.stable.github_raw_url+='?x',m=>m.stable.cnb_url='https://other.invalid',
    m=>m.stable.plus.github_url='javascript:void(0)',m=>m.stable.files.pop(),m=>m.stable.sha256='',
    m=>m.stable.asset_name='other.tar',m=>m.stable.size_bytes=6291457,m=>m.stable.size_bytes=0
  ]){
    const m=fresh();mutate(m);assert.throws(()=>pick(voice,'stable',m));
  }
  const probeUrls=['https://raw.githubusercontent.com/a78c7/touareg-cn-carplay-mods/main/tools/VERSION',
    'https://cnb.cool/a78c7/touareg-cn-carplay-mods/-/git/raw/main/tools/VERSION',
    'https://api.github.com/repos/a78c7/touareg-cn-carplay-mods/contents/tools/VERSION?ref=main'];
  for(let mask=0;mask<8;mask++){
    const probe=fixture({hook(url){if(!(mask&(1<<probeUrls.indexOf(url))))throw new TypeError('no route');}});
    assert.equal(probe.calls.length,0);
    await Promise.all([probe.$('btnOtaTest').onclick(),probe.$('btnOtaTest').onclick()]);
    assert.deepEqual(probe.calls.map(c=>c.url),probeUrls);
    for(const [i,{init}] of probe.calls.entries()){
      assert.equal(init.credentials,'omit');assert.equal(init.referrerPolicy,'no-referrer');
      assert.equal(init.mode,'cors');assert.equal(init.cache,'no-store');assert.equal(init.redirect,'error');
      assert.equal(init.body,undefined);assert(init.signal.aborted);
      if(i===2)assert.equal(JSON.stringify(init.headers),'{"Accept":"application/vnd.github.raw+json"}');
      else assert.equal(init.headers,undefined);
    }
    const msg=probe.$('otaTestMsg').textContent;
    if(mask){
      const labels=['GitHub','CNB','GitHub 备用'];
      const group=ok=>labels.filter((x,i)=>!!(mask&(1<<i))===ok).join('、');
      assert(msg.startsWith('手机能访问 '+group(true)+'。'),msg);
      if(mask!==7)assert(msg.includes(group(false)+' 暂不可用'),msg);
      assert.match(msg,/检查更新/);
    }else assert.match(msg,/三条线路都没读到/);
    assert(!msg.includes('v99.9'));
    assert.equal(probe.$('btnOtaTest').disabled,false);
    assert.equal(probe.$('otaDetail').hidden,undefined);
  }
  const invalidProbe=fixture({hook(url){
    if(url===probeUrls[0])return {ok:true,url,headers:{get:()=>8},arrayBuffer:async()=>Buffer.from('<html/>')};
    if(url===probeUrls[1])return {ok:true,url,headers:{get:()=>129}};
    return {ok:true,url,redirected:true};
  }});
  await invalidProbe.$('btnOtaTest').onclick();
  assert.match(invalidProbe.$('otaTestMsg').textContent,/三条线路都没读到/);
  const unavailable=fixture({hook(url){
    if(url===probeUrls[2])return;
    if(url.includes('/ota-channels/'))return {ok:false,status:404,url};
    throw new TypeError('blocked');
  }});
  await unavailable.$('btnOtaTest').onclick();await unavailable.check();
  assert.match(unavailable.$('otaTestMsg').textContent,/手机能访问 GitHub 备用/);
  assert.match(unavailable.$('otaMsg').textContent,/暂未找到可用的更新清单/);
  assert.equal(unavailable.uploads().length,0);
  const malformed=fixture({hook(url){
    if(url.includes('raw.githubusercontent.com'))return {ok:true,url,headers:{get:()=>1},arrayBuffer:async()=>Buffer.from('{')};
    return {ok:false,status:404,url};
  }});
  await malformed.check();
  assert.match(malformed.$('otaMsg').textContent,/更新清单格式有误/);
  const ok=fixture({car:voice,fallback:true});
  assert.equal(ok.calls.length,0);
  await ok.check();await Promise.all([ok.install(),ok.install()]);
  assert.equal(ok.uploads().length,1);
  assert.ok(ok.calls.some(x=>x.url===manifest.stable.plus.cnb_raw_url));
  for(const {url,init} of ok.calls){
    assert.equal(init.redirect,'error');
    if(url.startsWith('https:')){
      assert.equal(init.credentials,'omit');assert.equal(init.referrerPolicy,'no-referrer');
      assert.equal(init.headers,undefined);assert.equal(init.body,undefined);
      assert.ok(!url.includes('local-secret'));
    }else{
      assert.equal(init.mode,'same-origin');assert.equal(init.headers['X-Pin'],'local-secret');
      assert.ok(['/api/status','/api/ota/plan','/api/ota/upload'].includes(url));
    }
  }
  const {headers,body}=ok.uploads()[0].init;
  assert.equal(headers['X-OTA-Version'],'v25.4');assert.equal(headers['X-OTA-Package'],'plus');
  assert.equal(headers['X-Confirm-Parked'],'1');assert.equal(headers['X-Requested-With'],'touareg-webui');
  assert.equal(digest(body),digest(payload));
  assert.equal(ok.$('btnOtaRestart').hidden,false);
  ok.ctx.updateHeaderStatus({...voice,ota_restart_required:1,ota_ver:'v25.4'});
  assert.ok(ok.$('btnOtaCheck').disabled);
  ok.ctx.updateHeaderStatus({...voice,version:'v25.4',ota_ver:'v25.4',ota_voice_current:1,ota_restart_required:0});
  assert.equal(ok.$('btnOtaRestart').hidden,true);
  for(const options of [
    {confirm:false},{offline:true},{payload:Buffer.alloc(8192)},{payload:Buffer.alloc(8193)},{redirect:true},
    {plan:{ok:false,msg:'已是最新'}},{plan:{ok:true,package:'plus'}},
    {after:{...status,speed:1}},{after:{...status,speed:-1}},{after:{...status,ota_pending:1}},
    {after:{...status,ota_ver:'v27.0'}},{after:voice},{after:{...status,ota_restart_required:1}},
    {car:{...status,speed:0.1}},{car:{...status,speed:null}},{car:{...status,ota_pending:1}}
  ]){
    const f=fixture(options);await f.check();await f.install();
    assert.equal(f.uploads().length,0,JSON.stringify(Object.keys(options)));
  }
  for(const opts of [{denied:true},{drop:true}]){
    const f=fixture(opts);await f.check();await f.install();assert.equal(f.uploads().length,1);
    assert.equal(f.$('btnOtaRestart').hidden,true);
    if(opts.denied)assert.equal(f.ctx.PIN,'');
  }
  // Deterministic streams exercise the same first-byte, stall and total timers as the phone.
  const tar=(url,reader)=>({url,ok:true,headers:{get(){return null;}},body:{getReader:()=>reader}});
  const gh='https://raw.githubusercontent.com/',cn='https://cnb.cool/',api='https://api.github.com/';
  const all=f=>f.calls.filter(x=>x.url.startsWith('https://'));
  const waitForAbort=init=>new Promise((_,reject)=>{
    init.signal.addEventListener('abort',()=>reject(new TypeError('aborted')),{once:true});
  });
  const stalledProbe=fixture({timer:(cb,ms)=>setTimeout(cb,ms===5000?10:500),
    hook(url,init){if(!url.startsWith(api))return waitForAbort(init);}});
  await stalledProbe.$('btnOtaTest').onclick();
  assert.match(stalledProbe.$('otaTestMsg').textContent,/手机能访问 GitHub 备用/);
  assert(stalledProbe.calls.every(c=>c.init.signal.aborted));
  for(const kind of ['timeout','empty','stall','drop','hash','oversize','redirect','badJSON','headersOnly','total']){
    let triggered=false;
    const f=fixture({
      timer:(cb,ms)=>setTimeout(cb,ms===(kind==='stall'?12000:kind==='total'?45000:5000)?8:2000),
      async hook(url,init){
        if(!url.startsWith(gh))return;
        const json=url.endsWith('.json');
        if(json!==(kind==='badJSON'||kind==='timeout'))return;
        triggered=true;
        if(kind==='timeout')return waitForAbort(init);
        if(kind==='badJSON')return {ok:true,url,headers:{get:()=>1},arrayBuffer:async()=>Buffer.from('{')};
        if(kind==='redirect')return {ok:true,redirected:true,url:'https://evil.invalid/'};
        let i=0;
        return tar(url,{async read(){
          if(kind==='headersOnly')return waitForAbort(init);
          if(kind==='empty')return i++?waitForAbort(init):{value:new Uint8Array(0)};
          if(kind==='total'){if(init.signal.aborted)throw new TypeError('aborted');await new Promise(r=>setTimeout(r,2));return {value:payload.slice(0,1)};}
          if(kind==='oversize')return {value:Buffer.alloc(payload.length+1)};
          if(kind==='hash')return i++?{done:true}:{value:Buffer.alloc(payload.length)};
          if(i++===0)return {value:payload.slice(0,5)};
          if(kind==='drop')throw new TypeError('stream lost');
          return waitForAbort(init);
        }});
      }});
    await f.check();await f.install();
    assert(triggered&&all(f).some(x=>x.url.startsWith(cn)),kind);
    assert.equal(f.uploads().length,1,kind);
    assert.equal(digest(f.uploads()[0].init.body),digest(payload));
    assert(all(f).every(x=>x.init.signal.aborted));
  }
  const slow=fixture({timer:(fn,ms)=>setTimeout(fn,ms===5000?15:2000),
    hook(url){if(!url.endsWith('.tar'))return;
      let n=0;return tar(url,{async read(){
        if(!n++)return {value:payload.slice(0,100)};
        if(n===2){await new Promise(r=>setTimeout(r,35));return {value:payload.slice(100)};}
        return {done:true};
      }});}});
  await slow.check();await slow.install();
  assert.equal(slow.uploads().length,1);
  assert.equal(all(slow).length,2);
  const apiOnly=fixture({hook(url){if(!url.startsWith(api))throw new TypeError('down');}});
  await apiOnly.check();await apiOnly.install();
  assert.equal(apiOnly.uploads().length,1);
  assert.equal(all(apiOnly).length,6);
  for(const {url,init} of all(apiOnly)){
    assert.equal(init.credentials,'omit');assert.equal(init.referrerPolicy,'no-referrer');
    assert(!url.includes('local-secret'));assert(!init.body);
    if(url.startsWith(api))assert.equal(JSON.stringify(init.headers),'{"Accept":"application/vnd.github.raw+json"}');
    else assert(!init.headers);
  }
  const outage=fixture({hook(url){if(url.includes('.tar'))throw new TypeError('offline');}});
  await outage.check();await outage.install();assert.equal(outage.uploads().length,0);
  assert.match(outage.$('otaMsg').textContent,/未上传/);
  for(const host of ['release-assets.githubusercontent.com','github.com.invalid']){
    const data=fresh();data.stable.github_release_cors=true;
    const release=fixture({data,hook(url,init){
      if(!url.startsWith('https://github.com/'))return;
      assert.equal(init.redirect,'follow');assert(!init.headers&&init.credentials==='omit');
      return {ok:true,redirected:true,url:'https://'+host+'/file',headers:{get:()=>payload.length},
        arrayBuffer:async()=>payload};
    }});
    await release.check();await release.install();
    assert.equal(all(release)[1].url,data.stable.github_url);
    assert.equal(all(release).length,host==='github.com.invalid'?3:2);
    assert.equal(release.uploads().length,1);
  }
  const legacy=fixture({car:{...status,ota_protocol:1}});
  await legacy.check();assert.match(legacy.$('otaMsg').textContent,/兼容包/);
  legacy.$('otaFile').files=[{name:manifest.stable.asset_name,size:12345}];
  await legacy.$('btnOtaUpload').onclick();
  assert.equal(legacy.uploads().length,1);
  assert.equal(legacy.uploads()[0].init.headers['X-OTA-Package'],undefined);
  assert.ok(!legacy.calls.some(c=>c.url.startsWith('https://')||c.url==='/api/ota/plan'));
  for(const [file,kind] of [[manifest.stable.asset_name,'base'],[manifest.stable.plus.asset_name,'plus'],['legacy.tar',undefined]]){
    const local=fixture({car:voice});local.$('otaFile').files=[{name:file,size:10000}];
    await local.$('btnOtaUpload').onclick();
    assert.equal(local.uploads()[0].init.headers['X-OTA-Package'],kind);
    assert.equal(local.uploads()[0].init.headers['X-OTA-Version'],kind?'v25.4':undefined);
    assert.ok(!local.calls.some(c=>c.url.startsWith('https://')));
  }
  console.log('Online OTA: manifest, version and component selection, privacy, integrity, parking, acknowledgement and legacy upload passed');
}
main().catch(e=>{console.error(e);process.exitCode=1;});
