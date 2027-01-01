'use strict';
const $=id=>document.getElementById(id);
const $$=sel=>Array.from(document.querySelectorAll(sel));
const esc=x=>String(x??'').replace(/[&<>"']/g,v=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[v]));
const icon=n=>`<svg class="ico" aria-hidden="true"><use href="/icons.svg#${n}"></use></svg>`;
const num=n=>(n??0).toLocaleString('zh-CN');
const opt=(v,t,ck=false,dis=false)=>`<option value="${esc(v)}" ${ck?'selected':''} ${dis?'disabled':''}>${esc(t)}</option>`;
const set=(id,html)=>{if($(id)._last!==html){$(id).innerHTML=html;$(id)._last=html;}};
const txt=(id,s)=>{$(id).textContent=s??''};
const show=(id,on=true)=>{$(id).hidden=!on};
const pick=(id)=>$(id)?.value??'';
const flag=(id)=>!!$(id)?.checked;
const disabled=(a,b)=>{for(const n of $$(`[data-act="${a}"]`))n.disabled=!!b};
const size=n=>n>=1073741824?(n/1073741824).toFixed(2)+' GiB':n>=1048576?(n/1048576).toFixed(2)+' MiB':n>=1024?(n/1024).toFixed(1)+' KiB':num(n)+' B';
const pad=n=>String(n).padStart(2,'0');
const time=(s,long=false)=>{if(!s)return '—';const d=new Date(s);if(isNaN(+d))return '—';return (long?`${d.getFullYear()}-${pad(d.getMonth()+1)}-${pad(d.getDate())} `:'')+`${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`};
const elapsed=s=>s>=3600?`${Math.floor(s/3600)}:${pad(Math.floor(s/60)%60)}:${pad(s%60)}`:`${pad(Math.floor(s/60))}:${pad(s%60)}`;
const pill=(text,cl='',ico='')=>`<span class="tag ${cl}">${ico?icon(ico):''}${esc(text)}</span>`;
const statusLabel={pass:'通过',fail:'失败',warn:'待复查',error:'错误',pending:'未覆盖',na:'不适用'};
const badge=st=>pill(statusLabel[st]||'—',Object.hasOwn(statusLabel,st)?st:'');
const btn=(a,t,i='',cl='',off=false,extra='')=>`<button data-act="${a}" class="${cl}" ${off?'disabled':''} ${extra}>${i?icon(i):''}${esc(t)}</button>`;
const callout=(s,cl='info')=>`<div class="callout ${cl}">${icon(cl==='good'?'success':cl==='info'?'info':'warn')}<div class="grow">${s}</div></div>`;
const empty=(i,t,p='',a='')=>`<div class="empty-state">${icon(i)}<strong>${esc(t)}</strong>${p?'<p>'+esc(p)+'</p>':''}${a}</div>`;
const row=(a,b,c='')=>`<div class="compact-row"><span class="grow">${esc(a)}</span><strong>${esc(b)}</strong>${c}</div>`;
const dl=arr=>`<dl class="data-list">${arr.map(([k,v])=>`<dt>${esc(k)}</dt><dd>${esc(v||'—')}</dd>`).join('')}</dl>`;
const tile=(k,v,sub='',cl='')=>`<div class="readout ${cl}"><span>${esc(k)}</span><b>${esc(v)}</b>${sub?`<small>${esc(sub)}</small>`:''}</div>`;
const hashLine=s=>`<div class="hash"><span>${esc(s)}</span>${btn('copy','','copy','icon',false,`data-copy="${esc(s)}" title="复制校验值" aria-label="复制校验值"`)}</div>`;
const table=(heads,rows)=>`<div class="tablebox"><table><thead><tr>${heads.map(s=>'<th>'+esc(s)+'</th>').join('')}</tr></thead><tbody>${rows.map(a=>`<tr>${a.map(t=>`<td>${t}</td>`).join('')}</tr>`).join('')}</tbody></table></div>`;
const checkBox=(id,label)=>`<label class="checkbox"><input type="checkbox" id="${id}"><span>${esc(label)}</span></label>`;
const fields=(t,v,id,extra='')=>`<label>${esc(t)}<input id="${id}" autocomplete="off" value="${esc(v)}" ${extra}></label>`;
const wrap=(a,b)=>`<div class="wrap-between">${a}${b}</div>`;
let session=location.hash.slice(1)||sessionStorage.getItem('station-token')||'';
if(location.hash){sessionStorage.setItem('station-token',session);history.replaceState(null,'','/')}
let env,bench,radio,pkg,view='monitor',reading=false,working=false,done=false,missed=0,lastSession='',savedVersion='1.40',confirmTask=null,toastID,pollID;
let versionEntered=false;
let filters={cases:'全部',events:'本次连接'},activeReport=null,comparison=null,historyItems=[],logData=null;
let volumes=[],backups=[],chosen='',lastWrite=null,draft={},focusFile='',dirty=false,unsaved=false;
const pages={
 monitor:['实机监测','查看实时读数，测试 CI-V 通信与接收控制。'],
 validation:['功能验证','记录自动检查、操作回读和人工复测的结果。'],
 events:['异常与日志','查看问题发生时的电台状态，核对 P2.4 日志线索。'],
 reports:['测试报告','按轮次比较功能结果与通信表现，导出离线报告。'],
 package:['固件包编辑','验证固件内容，在独立的工作副本中修改版本与说明。'],
 apps:['数字模式补件','自动检测插入的 SD 卡，核对 Fusion P2.4 的 42 个应用和 6 个系统文件。'],
 setup:['安装与恢复','检查电台条件，制作 Fusion SD 卡或准备原厂恢复文件。'],
 sd:['写卡与备份','预检目标卡和文件差异，确认后才会写入。'],
 help:['使用指南','IC-705 · Windows 10 / 11 x64']
};
function toast(s,bad=false){
 clearTimeout(toastID);txt('toast',s);$('toast').className=bad?'bad':'';show('toast');
 toastID=setTimeout(()=>show('toast',false),bad?6000:3200);
}
function warn(s){
 set('alert',`<div class="callout error">${icon('warn')}<div class="grow">${esc(s)}</div>${btn('dismiss','','clear','icon',false,'aria-label="关闭提示"')}</div>`);show('alert');if(window.scrollY>35)window.scrollTo(0,0);
}
function fatal(head,detail){
 done=true;clearInterval(pollID);if($('modal').open)$('modal').close();
 set('fatal',`<div><h2>${esc(head)}</h2><p>${esc(detail)}</p></div>`);show('fatal');
}
async function api(action,obj={},file=null,download=false){
 const h={'X-Station-Session':session,'X-Station-Workspace':env?.Workspace||'','Content-Type':file?'application/octet-stream':'application/json'};
 if(file)h['X-File-Name']=encodeURIComponent(file.name);
 const r=await fetch('/api/'+action,{method:'POST',headers:h,body:file||JSON.stringify(obj),cache:'no-store',credentials:'omit'});
 if(r.ok&&download){saveBlob(await r.blob(),r.headers.get('X-Download-Name')||'Station-Desk.zip');return}
 let data;try{data=await r.json()}catch{throw new Error('本地服务未返回有效数据')}
 if(!r.ok){
  if(data.Radio&&env){radio=data.Radio;drawRadio(true)}
  if(r.status===409||r.status===403)fatal('会话已切换','请刷新此窗口，或重新打开 Station Desk。');
  throw new Error(data.Error||'请求未完成');
 }
 return data;
}
function saveBlob(blob,name){
 const link=document.createElement('a');link.href=URL.createObjectURL(blob);link.download=name;
 document.body.append(link);link.click();link.remove();setTimeout(()=>URL.revokeObjectURL(link.href),30000);
}
function saveJSON(value,name){saveBlob(new Blob([JSON.stringify(value,null,2)],{type:'application/json'}),name)}
async function task(label,fn){
 if(working||done)return;
 working=true;show('alert',false);txt('busyTitle',label);txt('busyDetail','请稍候…');
 const t=setTimeout(()=>show('busy'),220);
 const ti=setInterval(async()=>{try{const p=await api('progress');if(p&&working)txt('busyDetail',p.Text+(p.Total>1?` · ${p.Done}/${p.Total}`:''))}catch{}},600);
 try{await fn()}catch(err){if(!done)warn(err.message||String(err))}finally{clearTimeout(t);clearInterval(ti);show('busy',false);working=false}
}
function dialog(title,content,accept='',onAccept=null,opts={}){
 if($('modal').open)$('modal').close();
 txt('dialogTitle',title);
 $('dialogBody').innerHTML=content+'<p class="text-bad" id="modalError" role="alert" hidden></p>';
 $('dialogFoot').innerHTML=btn('cancel',accept?'取消':'关闭')+(accept?btn('accept',accept,'',opts.danger?'danger':'primary'):'');
 $('modal').classList.toggle('wide',!!opts.wide);
 confirmTask={onAccept,check:opts.check};$('modal').showModal();$('dialogBody').scrollTop=0;
 if(opts.focus){$(opts.focus)?.focus();$(opts.focus)?.select?.()}
}
function accept(){
 if(!confirmTask)return;
 const msg=confirmTask.check?.();
 if(msg){txt('modalError',msg);show('modalError');$('modalError').scrollIntoView({block:'nearest'});return}
 const fn=confirmTask.onAccept;confirmTask=null;$('modal').close();fn?.();
}
function reset(s){
 resetSetup();resetAppWatch();
 screenPair=[null,null];versionEntered=false;applyBench.lastCount=0;
 $('mode').selectedIndex=-1;$('filter').selectedIndex=-1;
 show('logContents',false);$('address').value='A4';$('baud').value='19200';$('freq').value='';$('port').value='';filters={cases:'全部',events:'本次连接'};
 env=s;pkg=s.Package;radio=s.Radio;bench=null;lastSession='';savedVersion='1.40';logData=null;lastWrite=s.Last;
 chosen='';volumes=[];backups=[];historyItems=[];activeReport=null;comparison=null;draft={};dirty=false;unsaved=false;
 txt('build','v'+env.Build);txt('envName',env.Demo?'演练环境':'本机环境');
 set('envIcon',icon(env.Demo?'lab':'shield'));txt('envTip',env.Demo?'模拟电台与虚拟卡':'USB · microSD');
 txt('switch',env.Demo?'切换到实机':'进入演练');
 $('modePill').classList.toggle('demo',env.Demo);
 set('modePill',icon(env.Demo?'lab':'shield')+(env.Demo?'演练模式':'实机模式'));
 renderPorts();initPackage();drawRadio(true);void refreshAppWatch();
}
function applyBench(data){
 const before=bench?.Run,live=bench?.Recording,lastIssues=before?.Issues?.length||0;
 bench=data;radio=data.Radio;
 if(!live&&data.Watch?.length&&(data.Watch.length>(applyBench.lastCount||0))) {
    const newest=data.Watch.at(-1);toast('巡检 · '+newest.Title,newest.Level==='error');
 }
 applyBench.lastCount=data.Watch?.length||0;
 if(live&&!data.Recording&&before?.ID===data.Run?.ID)toast('本轮测试已结束，可查看报告');
 if(before?.ID&&before.ID===data.Run?.ID&&data.Run.Issues.length>lastIssues){
  const item=data.Run.Issues.at(-1);toast(item.Code+' · '+item.Title,item.Level==='error');
 }
 drawRadio();
 if(!radio.Connected&&!radio.Auto&&view==='monitor')renderPorts();
 if(view==='validation')renderValidation();
 if(view==='events')renderEvents();
}
async function poll(){
 if(working||reading||done||!env)return;
 reading=true;const id=env.Workspace;
 try{
  const fresh=await api('bench/status');missed=0;
  if(!working&&id===env.Workspace){applyBench(fresh);await refreshAppWatch()}
 }catch(e){if(++missed>=4)fatal('与本机服务失去连接','请重新启动 Station Desk，确认软件仍在运行。已保存的实机报告和备份保留在电脑上。')}
 finally{reading=false}
}
async function refreshBench(){applyBench(await api('bench/status'))}
function pageActions(){
 const live=bench?.Recording;
 let a='';
 if(view==='monitor'||view==='validation'){
   a=live?btn('end','结束记录','stop'):btn('start','开始验证','play','primary',!radio?.Connected);
   if(view==='validation'&&bench?.Run)a=btn('export-live','导出本轮','download')+a;
 }
 if(view==='monitor'||view==='validation')a=btn('versions','版本核对','chip')+btn('screen-dialog','屏幕比对','monitor')+a;
 if(view==='setup')a=btn('setup-checklist','导出检查记录','report')+btn('setup-refresh','重新扫描','refresh');
 if(view==='package')a=pkg?btn('open-package','更换文件','folder')+btn('inspect','导出清单','report')+btn('goto-card','前往写卡','arrow','primary',!pkg.StageAllowed||dirty):'';
 if(view==='apps')a=btn('apps-rescan','重新检测','refresh');
 if(view==='events')a=btn('save-events','导出异常','download','',!events().length);
 if(view==='reports')a=btn('list','刷新','refresh')+btn('export-report','导出报告包','download','primary',!activeReport);
 set('actions',a);
}
function go(name){
 if(!Object.hasOwn(pages,name))return;view=name;
 for(const n of $$('.page'))n.hidden=n.id!==name;
 for(const n of $$('nav button, .rail-bottom button[data-nav]')){
   if(n.dataset.nav===name)n.setAttribute('aria-current','page');else n.removeAttribute('aria-current')
 }
 const [t,s]=pages[name];txt('pageTitle',t);
 txt('subtitle',name==='monitor'&&env.Demo?'当前数据来自模拟电台，不会连接或修改实际设备。':s);
 show('alert',false);pageActions();window.scrollTo(0,0);
 drawAppWatch();
 if(name==='monitor'){drawRadio(true);renderPorts()}
 if(name==='validation')renderValidation();
 if(name==='events'){filters.events=bench?.Run?'本轮测试':'本次连接';renderEvents();renderLogs()}
 if(name==='reports')task('载入报告',listReports);
 if(name==='package')drawPackage();
 if(name==='setup'){setupLock();wizard.region='';drawSetup();task('检查读卡器和恢复库',refreshSetup)}
 if(name==='sd'){renderCard();task('扫描读卡器',cardList)}
}
function drawRadio(force=false){
 if(!radio||!env)return;
 const r=radio,connected=r.Connected;
 show('guard',!!r.ControlGuard);if(r.ControlGuard)set('guard',callout(esc(r.ControlGuard),'error'));
 const top=$('topStatus');top.classList.toggle('online',connected);
 set('topStatus',`<span class="dot"></span>${esc(connected?env.Demo?'模拟已连接':'CI-V 已连接':r.Auto?'自动查找中':'未连接')}`);
 txt('topConnection',connected?`${r.Device.Name}  ·  ${r.Address}h  ·  ${r.Baud} bps`:'');
 const rec=bench?.Recording;
 show('livePill',rec);show('recordDot',rec);if(rec)set('livePill',`<span class="dot"></span>记录 ${elapsed(bench.Run.Elapsed)}`);
 const count=Math.max(bench?.Run?.Issues?.length||0,bench?.Watch?.length||0);
 txt('issueBadge',count);show('issueBadge',count>0);pageActions();
 if(appLockChanged())drawAppWatch();
 if(view==='setup'&&wizard.lock!==sdLocked()){setupLock();wizard.region='';drawSetup()}
 if(view!=='monitor'&&!force)return;
 if(connected&&r.Session!==lastSession){
   lastSession=r.Session;$('mode').value=r.Reading.Mode;$('filter').value=String(r.Reading.Filter||1);
   $('freq').value=(r.Reading.Frequency/1e6).toFixed(6);
 }
 drawTuner();
 show('linkInfo',connected);show('linkForm',!connected);show('scan',!connected);
 for(const id of ['port','address','baud'])$(id).disabled=!!r.Auto;
 if(connected){
   const info=r.P2?'Fusion P2.4 · 已读出':r.Device.P2?'P2.4 待诊断':env.Demo?'1.40 · 演练值':savedVersion+' · '+(versionEntered?'手动记录':'待核对');
   set('linkInfo',`<div class="panel-state"><b>${esc(r.Device.Label)}</b><small>${esc(r.Device.USB||r.Device.Kind)}</small></div>`+
    dl([['通信端口',r.Device.Name+' · '+r.Baud+' bps'],['电台地址 / ID',r.Address+'h / '+r.Reading.Address+'h'],['系统版本',info],['串口驱动',r.Device.Driver||(env.Demo?'模拟接口':'未读出')],['重连方式',r.Auto?'自动':'手动']]));
 }else{
    txt('linkTip',r.Problem||'请使用数据线连接电台。未找到明确的端口 A 时，请按设备管理器手选。');
 }
 set('linkActions',connected?btn('disconnect','断开','connect')+btn('test','只读自检','pulse','primary'):r.Auto?btn('disconnect','停止自动查找','stop'):btn('connect',pick('port')?'连接所选端口':'启用自动连接','connect','primary'));
 const lock=!connected||!!r.ControlGuard||r.Reading.TX||bench?.Run?.Target?.Status==='running';
 for(const id of ['freq','mode','filter'])$(id).disabled=lock;
 disabled('setfreq',lock);disabled('setmode',lock);disabled('test',!connected);
 const last=r.LastControl;
 show('lastControl',!!last&&connected);
 if(last)set('lastControl',`<div class="gap-top">${callout(esc(last.Title+' · '+(last.OK?'回读一致 · '+last.Value:last.Problem)),last.OK?'good':'error')}</div>`);
 txt('testTime',r.DiagnosticTime?'最近自检 '+time(r.DiagnosticTime):'等待连接');
 set('checkRows',['电台识别','工作频率','模式与滤波器','收发状态','信号电平'].map((n,i)=>{
   const c=r.Checks?.[i];return row(n,c?.Value||'—',c?`<code>${c.Millis} ms</code>`+pill(c.OK?'通过':'失败',c.OK?'good':'error'):pill('未测'));
 }).join(''));
 disabled('frames',!r.Checks?.length);
 txt('meterTime',r.MeterTime?time(r.MeterTime):'未采集');
 const meters=r.Meters||[];
 set('meters',meters.length?`<div class="meterbox">${meters.map(m=>tile(m.Title,m.OK?m.Value:'未读到',m.OK?'原始值 '+m.Raw:m.Code)).join('')}</div><p class="hint gap-top">${r.Profile==='stock'?'Vd 与 Id 由仪表刻度估算。发射仪表仅在电台已处于 TX 时读取。':'按当前接口能力取样，仅显示开放的仪表项目。'}</p>`:empty('pulse','暂无电台读数','连接后自动读取当前固件支持的仪表。'));
 drawSettings();drawP2();
}
function renderPorts(){
 const ps=radio.Ports||[],old=pick('port');
 const label='自动识别 IC-705 · '+ps.filter(p=>p.Auto).length+' 个匹配';
 set('port',opt('',label)+ps.map(p=>opt(p.Key,p.Name+' · '+p.Label+(p.Blocked?'（非 CI-V）':''),false,p.Blocked)).join(''));
 $('port').value=ps.some(p=>p.Key===old&&!p.Blocked)?old:'';
}
function drawTuner(){
 const r=radio,rd=r.Reading,ok=r.Connected;
 let digits=ok?Math.floor(rd.Frequency/1e6)+'.'+String(Math.floor(rd.Frequency/1000)%1000).padStart(3,'0'):'--.---';
 let end=ok?String(rd.Frequency%1000).padStart(3,'0'):'---';
 const sig=ok?rd.Signal:0;
 const marks=[[0,'S0'],[40,'3'],[67,'5'],[93,'7'],[120,'9'],[160,'+20'],[201,'+40'],[241,'+60']];
 const scale=`<svg class="gauge" viewBox="0 0 504 37" role="img" aria-label="信号电平 ${ok?sig:'未连接'}">${Array.from({length:63},(_,i)=>`<rect x="${i*8}" y="2" width="6" height="10" rx="1.5" fill="${i*255/63<sig?(i>=50?'#f8ab60':i>=30?'#76d4dd':'#4bdfbb'):'#365164'}"/>`).join('')}${marks.map(([n,s])=>`<text x="${n*501/255}" y="31" font-size="12" font-family="Segoe UI, sans-serif" fill="#afc7d8" text-anchor="${n===0?'start':'middle'}">${s}</text>`).join('')}</svg>`;
 const pts=bench?.Points||[];
 let curve='',activePoint=false,last=null;
 for(let i=0;i<pts.length;i++){
    const p=pts[i];if(!p.Online){activePoint=false;last=null;continue}
    const x=400-((pts.length-1-i)*400/59),y=43-p.Signal*39/255;curve+=(activePoint?'L':'M')+x.toFixed(2)+' '+y.toFixed(2)+' ';activePoint=true;last={x,y};
 }
 const graph=`<svg viewBox="0 0 406 48" preserveAspectRatio="none" role="img" aria-label="最近六十个信号采样点">${[8,24,40].map(y=>`<path d="M0 ${y}h405" stroke="#375266" stroke-dasharray="3 5"/>`).join('')}<path fill="none" stroke="#5ce5c5" d="${curve}" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round" vector-effect="non-scaling-stroke"/>${last?`<circle cx="${last.x}" cy="${last.y}" r="3" fill="#73f5cf"/>`:''}</svg>`;
 $('tuner').classList.toggle('off',!ok);
 set('tuner',`<div class="wrap-between"><div class="hstack">${ok?`<span class="chip ${rd.TX?'tx':'rx'}"><span class="dot"></span>${rd.TX?'TX':'RX'}</span><span class="chip mode">${esc(rd.Mode)}</span><span class="chip">${rd.Filter?'FIL'+rd.Filter:'—'}</span>`:'<span class="chip">等待 CI-V</span>'}</div><span class="quiet">${icon('clock')}${ok?'更新于 '+time(rd.Updated):'尚未读取'}</span></div>
 <div class="frequency"><span>${digits}<span class="enddigits">.${end}</span></span><small>MHz</small></div>
 <div><div class="addressrow"><span>S 表 · 接收信号</span><span class="mono">${ok?sig:'—'} / 255</span></div>${scale}</div>
 <div class="spark"><div><strong>信号趋势</strong><div class="hint">${pts.length?'最近 '+pts.length+' 个采样点':'等待首个采样点'}</div></div><div>${graph}</div></div>`);
}
function drawP2(){
 const p=radio.P2,possible=env.Demo||radio.Device?.P2;
 let body=`<div class="panelhead"><h2>${icon('chip')}Fusion P2.4 诊断</h2>${p?pill('控制台 · '+p.Port,'good'):pill('独立诊断口')}</div>`;
 if(p){
  body+=`<p class="gap-bottom">${esc(p.Banner)} · ${time(p.Time)}</p><div class="statgrid">${tile('接收 DSP',p.DSP,p.Answered+' / '+p.Polls+' 应答',p.DSP==='无应答'?'bad':'')}${tile('堆内存可用',size(p.Free),'最低 '+size(p.Minimum))}${tile('界面轮次',num(p.Frames),'最慢 '+p.WorstMS+' ms')}${tile('CI-V 拒绝',p.NG,'共 '+p.Requests+' 帧')}</div>
  <p class="hint gap-top"><strong>开机读数</strong>　${esc(p.Live?.Summary||'未收到完整样本')}<br>USB 断开后停止监测。唤醒配置仅说明固件设计，关机橙灯、电流和停充需单独验证。</p>
  ${p.Clock?`<p class="hint gap-top"><strong>校时状态</strong>　${esc(p.Clock.Summary)}</p>`:p.ClockSeen?'<p class="hint gap-top">校时快照无效</p>':''}
  ${p.Home?`<p class="hint gap-top"><strong>主页</strong>　${esc(p.Home.Tuning)}<br><strong>接收参数</strong>　${esc(p.Home.Receive)}</p>`:p.HomeSeen?'<p class="hint gap-top">主页快照无效</p>':''}
  ${p.Panel?`<p class="hint gap-top"><strong>接收面板</strong>　${esc(p.Panel.Tuning)}<br><strong>滤波器</strong>　${esc(p.Panel.Filter)}</p>`:p.PanelSeen?'<p class="hint gap-top">面板快照不完整，请回到接收主屏复核。</p>':''}
  <div class="gap-top wrap-between"><span class="hint">${p.LabelAt?'发布标题 '+esc(p.Label||'未读出')+' · '+esc(p.LabelNote)+' · '+time(p.LabelAt)+'<br>':''}USB 复位 ${p.Resets} · 音频 ${esc(p.Audio)} · 丢包 ${p.Dropped<0?'—':p.Dropped} · 欠载 ${p.Underruns<0?'—':p.Underruns} · 日志 ${esc(p.CardLog)} · 已收到 ${p.LogErrors} 错误 / ${p.LogWarnings} 警告</span><div class="actions">${btn('label','读取卡内版本','sd','small',radio.Reading.TX)}${btn('unlink','断开诊断','','small')}${btn('probe','读取并检查 DSP','pulse','small',radio.Reading.TX)}</div></div>`;
 }else{
  body+=wrap(`<p class="grow">${esc(radio.ConsoleError||(possible?'通过 info 和 rxcheck 读取系统标识、堆内存、界面轮次与 DSP 状态。':'需启用 Fusion P2.4 的 CI-V USB 并连接 MI_02。原厂 1.40 没有此诊断口。'))}</p>`,btn('p2','连接诊断口','terminal','',!possible||!radio.Connected||radio.Reading.TX));
 }
 set('p2Panel',body);
}

function connectDialog(){
 const key=pick('port'),p=radio.Ports?.find(p=>p.Key===key),addr=pick('address').trim().toUpperCase(),baud=Number(pick('baud'));
 if(!/^[A-F0-9]{2}$/.test(addr)||parseInt(addr,16)===0||parseInt(addr,16)>=224){warn('请输入 01–DF 范围的两位 CI-V 十六进制电台地址，例如 A4。');return}
 if(env.Demo){radioAction('connect',{Key:key,Address:addr,Baud:baud,Safe:true,Manual:true});return}
 const manual=!!key&&!p?.Auto;
 dialog('连接前核对',dl([['串口',p?p.Label:'自动查找唯一匹配的 CI-V 口'],['参数',addr+'h · '+baud+' bps · 8N1']])+
 callout('串口驱动在打开瞬间可能改变 DTR / RTS。请先在电台关闭串口发射和电键映射。','warn')+
 '<p>SET → Connectors → USB SEND/Keying</p>'+checkBox('safe','已确认 USB SEND、USB Keying (CW)、USB Keying (RTTY) 都是 OFF。')+
 (manual?checkBox('manual','已在设备管理器核对所选设备是目标 IC-705 的 CI-V 端口，且未被其他程序使用。'):'')+
 (key?'<label class="checkbox"><input type="checkbox" id="reconnect" checked><span>断线后自动重连本次确认的设备端口</span></label>':'')+'<p class="hint">连接后只读自检。自动模式每 4 秒重试一次，已连接过的会话只重连相同设备。</p>',
 key?'连接并读取':'启用自动连接',()=>radioAction('connect',{Key:key,Address:addr,Baud:baud,Safe:true,Manual:manual,Reconnect:flag('reconnect')}),
 {check:()=>!flag('safe')||(manual&&!flag('manual'))?'请先确认以上设置。':''});
}
function confirmDisconnect(){
 const fn=()=>radioAction('stop');
 if(bench?.Recording)dialog('结束本轮并断开',callout('当前正在进行验证，断开后将结束本轮并保存已采集数据。','warn'),'结束并断开',fn);
 else fn();
}
async function benchAction(op,m={},label='读取验证数据',after=null){
 return task(label,async()=>{applyBench(await api('bench/'+op,m));if(after)after()})
}
function radioAction(op,m={}){
 return task(op==='connect'?'连接电台':op==='test'?'执行只读自检':'操作电台',async()=>{
   try{radio=await api('radio/'+op,m)}
   catch(e){if(op==='connect'&&radio.Auto&&!radio.Connected){renderPorts();toast('已启用查找 · '+radio.Problem);return}throw e}
   await refreshBench();renderPorts();drawRadio(true);if(view==='sd'){renderCard();await cardList()}else if(view==='setup'){await refreshSetup()}
   toast(({scan:'已刷新串口列表',connect:'已连接并完成通信自检',test:'五项核心查询通过',stop:'已停止连接',control:'设置成功，回读一致'})[op]);
 })
}
function showFrames(){
 const entries=[...(radio.Checks||[]),...(radio.LastControl?[radio.LastControl]:[])];
 const rows=entries.map(c=>`<div><div class="wrap-between"><strong>${esc(c.Title)}</strong>${pill((c.OK?c.Value:c.Problem)+' · '+c.Millis+' ms',c.OK?'good':'error')}</div><div class="frame">→ ${esc(c.Request)}<br>← ${esc(c.Reply||'未收到完整应答')}</div></div>`).join('');
 dialog('最近自检与控制帧',rows+'<p class="hint">回包已过滤本地回显和无关地址。设置项末尾同时列出 ACK 与回读结果。</p>','导出 JSON',()=>saveJSON({Demo:env.Demo,Time:radio.DiagnosticTime,Items:entries,Meters:radio.Meters},'IC705-CIV.json'),{wide:true});
}
function setTarget(mode){
 if(!radio.Connected||radio.Reading.TX||bench.Run?.Target?.Status==='running'){warn('仅能在接收状态和面板检查之外控制电台。');return}
 const prev=radio.Reading,req={Previous:prev,Session:radio.Session,Confirm:true,Action:mode?'mode':'frequency'};
 let name,old,goal;
 if(mode){
   req.Mode=pick('mode');req.Filter=Number(pick('filter'));
   name='工作模式';old=prev.Mode+' · FIL'+prev.Filter;goal=req.Mode+' · FIL'+req.Filter;
 }else{
   const v=pick('freq').trim();
   if(!/^\d{1,3}(\.\d{1,6})?$/.test(v)){warn('用 MHz 输入频率，最多 6 位小数，例如 14.074000。');return}
   const hz=Math.round(Number(v)*1e6);
   if(!((hz>=30000&&hz<200000000)||(hz>=400000000&&hz<=470000000))){warn('本工具的接收控制范围为 0.030000–199.999999 MHz 和 400.000000–470.000000 MHz。');return}
   req.Frequency=hz;name='接收频率';old=(prev.Frequency/1e6).toFixed(6)+' MHz';goal=(hz/1e6).toFixed(6)+' MHz';
 }
 if(old===goal){toast('目标与当前读数相同，请选择不同的值进行验证。');return}
 dialog('设置'+name,dl([['目标设备',env.Demo?'模拟电台':radio.Device.Label],['原值',old],['新值',goal]])+callout('会改变当前工作参数，不自动恢复。请在电台 VFO 接收状态下测试。遇到 TX 或面板设置已变会停止。','warn'),'确认设置并回读',()=>radioAction('control',req));
}
function consoleDialog(){
 const options=(radio.Ports||[]).filter(p=>p.Console);
 const sessionID=radio.Session;
 if(!env.Demo&&options.length!==1){warn('需要唯一的 P2.4 MI_00 控制台和 MI_02 CI-V 口。请检查设备管理器并重新扫描。');return}
 dialog('P2.4 接收诊断',dl([['CI-V',radio.Device.Name],['控制台',env.Demo?'SIM-INFO':options[0].Label],['定时查询','info · rxcheck']])+
 callout(env.Demo?'将显示模拟的版本、运行统计和 DSP 计数。':'P2.4 的独立控制台需要 DTR 打开会话。只在已确认是 P2.4 的 MI_00 上启用，CI-V 端口保持 DTR 和 RTS 关闭。',env.Demo?'info':'warn')+
 (env.Demo?'':checkBox('p2safe','两端口属于同一台已运行 Fusion P2.4 的电台，控制台未被其他软件使用。'))+
 '<label class="checkbox"><input type="checkbox" id="readLabel" checked><span>连接时读取卡内版本标题并核验 LANG.TXT</span></label>'+
 '<p class="hint">连接后约每 8 秒读取一次 info。测试期间约每 30 秒在 RX 状态检查一次 DSP。若 DSP 不响应，电台自身可能显示提醒。</p>',
 '开始诊断',()=>benchAction('p2',{Key:options[0]?.Key||'',Session:sessionID,Confirm:true,ReadLabel:flag('readLabel')},'检查 P2.4 运行状态',()=>toast('P2.4 诊断口已连接')),
 {check:()=>!env.Demo&&!flag('p2safe')?'请先确认设备身份。':''});
}
function startDialog(){
 if(!radio.Connected){warn('请先连接电台');return}
 const now=new Date(),hint=radio.P2?'Fusion '+(radio.P2.Label||'P2.4'):savedVersion;
 const start=env.Demo?'演练 · ':'';const id=radio.Session;
 dialog('开始一轮验证',
 fields('测试名称',start+'接收验证 '+pad(now.getMonth()+1)+pad(now.getDate())+'-'+pad(now.getHours())+pad(now.getMinutes()),'runTitle','maxlength="64"')+
 fields('本轮固件版本标签',hint,'runTag','maxlength="40"')+
 '<div class="hint">请以电台实际版本为准。CI-V ID 不代表固件版本。运行时自报标识将另行保存。</div>'+
 `<label>记录时长<select id="duration">${[[0,'手动结束'],[30,'30 秒 · 快速检查'],[120,'2 分钟'],[600,'10 分钟'],[3600,'1 小时'],[14400,'4 小时'],[28800,'8 小时'],[86400,'24 小时']].map(([n,s])=>opt(n,s)).join('')}</select></label>`+
 (pkg?callout('关联当前工作副本 '+esc(pkg.Name)+' · '+esc(pkg.Meta.Version)+'。文件信息仅用于追溯，不能证明已安装。'):'')+
 callout('约每 2 秒采样一次。仅自动读取，应用设置仍会单独确认。测试时请保持窗口开启，电脑不要休眠。')+
 (env.Demo?'<p class="hint">演练记录与实机记录隔离。离开前请导出。</p>':''),
 '开始记录',()=>{
   const title=pick('runTitle').trim(),tag=pick('runTag').trim();savedVersion=tag;versionEntered=true;
   benchAction('start',{Title:title,Version:tag,Session:id,Seconds:Number(pick('duration'))},'建立本轮测试',()=>{filters.cases='全部';go('validation');toast('已开始记录，自动项目只读取状态')});
 },{check:()=>!pick('runTitle').trim()||!pick('runTag').trim()?'请填写完整的轮次和版本信息。':''});
}
function statHTML(r){
 const err=r.Issues.filter(v=>v.Level==='error').length,warn=r.Issues.length-err;
 return `<div class="statgrid">${tile('有效采样轮次',num(r.OKCycles)+' / '+num(r.Cycles),'核心查询 '+num(r.CoreReads)+' 次')+
 tile('P95 响应时间',r.CoreReads?r.P95MS+' ms':'—','峰值 '+r.PeakMS+' ms')+
 tile('连接中断',r.Drops+' 次','重连 '+r.Reconnects+' 次',r.Drops?'bad':'')+
 tile('异常类型',r.Issues.length,err+' 类错误 · '+warn+' 类待复查',err?'bad':'')}</div>`;
}
const filtersHTML=(arr,key)=>arr.map(t=>btn('filter',t,'',filters[key]===t?'selected':'',false,`data-filter="${key}" data-value="${esc(t)}"`)).join('');
function renderValidation(){
 if(!bench)return;
 const r=bench.Run,live=bench.Recording;
 set('runBanner',(bench.Problem?callout(esc(bench.Problem)+' '+btn('save-run','重试保存','','small'),'error'):'')+
 (r?statHTML(r):callout(radio.Connected?'连接巡检正在运行。点击“开始验证”创建有版本标签、可对比和导出的测试记录。':'请先连接电台，或进入演练模式体验自动验证。')));
 set('caseFilter',filtersHTML(['全部','自动','P2.4','操作','人工'],'cases'));show('caseFilter',!!r);
 if(r){
  const cases=r.Cases.filter(c=>filters.cases==='全部'||filters.cases===c.Method);
  txt('caseCount',r.Cases.filter(c=>c.Status==='pass').length+' / '+r.Cases.length+' 通过');
  set('caseRows',cases.map(c=>`<button class="case-row" data-act="case" data-id="${esc(c.ID)}"><span class="code">${esc(c.ID)}</span><div class="grow"><strong>${esc(c.Name)}</strong><small>${esc(c.Method)} · ${esc(c.Detail||c.How)}</small></div>${badge(c.Status)}${icon('chevron')}</button>`).join(''));
  set('runInfo',`<div class="panelhead"><h2>本轮信息</h2>${pill(live?'记录中':'已结束',live?'good':'')}</div><h3 class="break gap-bottom">${esc(r.Title)}</h3>`+
    dl([['版本标签',r.Device.ReportedVersion],['CI-V 端口',r.Device.Port],['记录时长',elapsed(r.Elapsed)+(r.Duration?' / '+elapsed(r.Duration):'')],['关联文件',r.FileName],['自报标识',r.Device.RuntimeBanner]])+
    `<div class="gap-top actions">${btn('goto-monitor','控制与诊断','sliders','small')+btn('add-note','记录问题','plus','small')}</div>`);
  set('runEvents',`<div class="panelhead"><h2>本轮异常</h2>${btn('goto-events','查看全部','','link thin')}</div>`+
   (r.Issues.length?r.Issues.slice(-4).reverse().map(f=>`<div class="compact-row">${badge(f.Level)}<span class="grow">${esc(f.Title)}</span>×${f.Count}</div>`).join(''):'<p class="hint">尚未记录到异常。未覆盖项目仍需测试。</p>'));
 }else{
   txt('caseCount','');set('caseRows',empty('checklist','还没有测试轮次','开始后会根据电台接口、回读结果和人工记录逐项判定。',radio.Connected?btn('start','开始验证','play','primary'):btn('goto-monitor','连接电台','connect','primary'))+
    [['自动读取','CI-V 识别、频率、模式、收发、S 表和通信稳定性'],['P2.4 诊断','内存、界面轮次、接收 DSP 和音频计数'],['操作回读','经确认后测试频率及模式设置与回读一致性'],['人工验证','开机、传图、SSTV、数字模式、天气与卫星等']].map(([a,b])=>`<div class="compact-row">${pill(a)}<span class="grow">${esc(b)}</span></div>`).join(''));
   set('runInfo','<h2 class="gap-bottom">测试顺序</h2><ol class="steps"><li>保留一轮原厂 1.40 实机记录作基准。</li><li>记录目标版本和接收条件，按原步骤复测。</li><li>在测试报告中选择两轮记录进行比较。</li></ol>');
   set('runEvents','<h2 class="gap-bottom">自动记录范围</h2><p>程序不会自动发射。协议回包、计数和通信异常可自动发现；触摸、图像和射频性能需配合现场验证。</p>');
 }
 drawPanelCheck();show('faults',env.Demo);
 if(env.Demo)set('faults',`<div class="panelhead"><h2>${icon('lab')}故障演练</h2>${pill('仅模拟','warn')}</div><p class="hint gap-bottom">点选故障可检查报警与回读逻辑。记录中会写入演练报告。</p><div class="actions">${[['config','设置改变'],['mismatch','回读不符'],['dsp','DSP 无应答'],['console-log','P2.4 日志警告'],['bcd','无效 BCD'],['drop','USB 断开'],['tx',radio.Reading.TX?'恢复 RX':'模拟 TX 状态']].map(([v,n])=>btn('fault',n,'','small',!radio.Connected||(radio.Reading.TX&&v!=='tx'),`data-id="${v}"`)).join('')}</div>`);
}
function caseDialog(id){
 const r=bench.Run,c=r?.Cases.find(c=>c.ID===id);if(!c)return;
 const text=wrap(pill(c.Method+' · '+c.ID),badge(c.Status))+'<p>'+esc(c.How)+'</p>'+(c.Detail?callout(esc(c.Detail),c.Status==='fail'?'error':'info'):'');
 if(id==='A06'){versionDialog();return}
 if(id==='A05'){screenDialog();return}
 if((id==='C08'||id==='C09')&&r.Setup){showSettings(r.Setup);return}
 if(id==='A03'&&bench.Recording&&!bench.Run?.Target?.Status?.includes('running')){targetDialog();return}
 if(id==='A04'&&bench.Recording){stepDialog();return}
 if(c.Method!=='人工'){
   const action=c.Method==='操作'||c.Method==='P2.4';
   dialog(c.Name,text+dl([['检查次数',String(c.Runs)],['失败次数',String(c.Failures)]])+'<p class="hint">本轮中曾经失败的项目会保留失败状态。修复后请另开一轮验证。</p>',action?'前往监测页':'',()=>{go('monitor');if(c.Method==='P2.4')$('p2Panel').scrollIntoView()});return
 }
 dialog(c.Name,text+`<label>实测结论<select id="noteResult">${['fail','warn','pass','na'].map(k=>opt(k,statusLabel[k])).join('')}</select></label><label>记录复现步骤、期望和实际结果<textarea maxlength="600" rows="5" id="noteText" placeholder="请勿填写密码、定位或其他敏感信息"></textarea></label><div class="hint">记录会追加到本轮报告。已发生的失败会保留。</div>`,'保存记录',()=>{
   benchAction('note',{ID:r.ID,Case:c.ID,Status:pick('noteResult'),Note:pick('noteText')},'写入本轮报告',()=>toast('人工复测记录已保存'));
 },{check:()=>!pick('noteText').trim()?'请填写实际情况或未测原因。':''});
}
function events(){return (filters.events==='本轮测试'?bench?.Run?.Issues:bench?.Watch)||[]}
function eventRows(arr){
 if(!arr?.length)return empty('shield','没有记录到异常','自动检查仅覆盖可观测的信号、通信和状态。');
 return [...arr].reverse().map(f=>`<div class="event">${wrap(`<div class="hstack">${badge(f.Level)}<code>${esc(f.Code)}</code><small>${esc(f.Category)}</small></div>`,`<span class="quiet">${time(f.Last)} · ×${f.Count}</span>`)}<h3>${esc(f.Title)}</h3><p>${esc(f.Evidence)}</p><details data-finding="${esc(f.Level+' '+f.Code+' '+f.Title)}"><summary>问题上下文与建议</summary><p>${esc(f.Next)}</p>
 <p class="hint">首次 ${time(f.First,true)} · 最近 ${time(f.Last,true)}<br>最近状态 ${f.State?.Frequency?esc((f.State.Frequency/1e6).toFixed(6)+' MHz　'+f.State.Mode+'　FIL'+f.State.Filter+(f.State.TX?'　TX':'　RX')):'未取得'}</p>
 ${traceContext(f)}${f.Request?`<div class="frame">→ ${esc(f.Request)}<br>← ${esc(f.Reply||'无有效回包')}</div>`:''}</details></div>`).join('');
}
function renderEvents(){
 set('eventFilter',filtersHTML(bench?.Run?['本次连接','本轮测试']:['本次连接'],'events'));
 const expanded=new Set($$('#eventRows details[open]').map(v=>v.dataset.finding));
 set('eventRows',eventRows(events()));for(const n of $$('#eventRows details'))if(expanded.has(n.dataset.finding))n.open=true;pageActions()
}
function logHTML(d){
 return `<div class="statgrid">${tile('可识别行',num(d.Records),'跳过 '+d.Skipped+' 行')+tile('错误',d.Errors,'E 级')+tile('警告',d.Warnings,'W 级')+tile('严重线索',d.Fatal,'关键字匹配',d.Fatal?'bad':'')}</div><p class="hint gap-top gap-bottom">${esc(d.Message)} 已隐藏 ${d.Filtered} 条可能敏感的摘要。</p>`+
 (d.Findings?.length?table(['日志文件','运行秒数','级别','摘要'],[...d.Findings].reverse().map(v=>[esc(v.File+' #'+v.Line),esc(v.Elapsed),pill(v.Level,v.Level==='W'?'warn':'error'),esc(v.Tag+' · '+v.Detail)])):'')
}
function renderLogs(){
 show('logContents',!!logData);if(!logData)return;
 set('logContents',`<div class="panelhead"><h2>SD 日志分析</h2><div class="actions">${btn('save-log','导出摘要','download','small')+btn('attach-log','附到本轮报告','plus','small',!bench?.Run)}</div></div>`+logHTML(logData));
}
function logCard(){
 task('查找 IC-705 卡',async()=>{
  await cardList();
  const valid=volumes.filter(v=>v.State!=='invalid');
  if(!valid.length)throw Error('没有可读取的 IC-705 卡，请插入读卡器或直接打开日志文件。');
  dialog('读取 P2.4 日志',`<label>卡片<select id="logVolume">${valid.map(v=>opt(v.ID,v.Drive+'　'+v.Label,v.State==='shackbox'||v.State==='fusion')).join('')}</select></label>`+callout('仅读取所选卡 IC-705 目录内的 LOG.TXT 和 LOG1–3.TXT，不改动卡片。'),'扫描日志',()=>task('解析日志',async()=>{
    logData=await api('bench/log-sd',{VolumeID:pick('logVolume')});renderLogs();$('logContents').scrollIntoView();
  }));
 });
}

async function listReports(){
 const old=pick('reportCurrent');historyItems=await api('bench/list');comparison=null;
 const name=h=>`${h.Version} · ${h.Title} · ${time(h.Started,true)}`;
 const items=historyItems.map(h=>opt(h.ID,name(h)+(h.Ended?'':'（未结束）'))).join('');
 $('reportCurrent').innerHTML=items||opt('','暂无报告');$('reportCurrent').disabled=!items;
 if(old&&historyItems.some(h=>h.ID===old)&&bench?.Run?.ID!==historyItems[0]?.ID)$('reportCurrent').value=old;
 txt('reportHome','最近 40 轮 · '+(bench?.Folder||'本机记录'));
 await loadReport()
}
async function loadReport(){
 comparison=null;const id=pick('reportCurrent'),avail=historyItems.filter(h=>h.ID!==id&&h.Ended);
 $('reportBase').innerHTML=opt('','选择另一轮已完成的记录')+avail.map(h=>opt(h.ID,h.Version+' · '+h.Title+' · '+time(h.Started,true))).join('');
 $('reportBase').disabled=!avail.length;disabled('compare',!avail.length);
 activeReport=id?await api('bench/read',{ID:id}):null;
 drawReports()
}
function drawReports(){
 pageActions();
 const r=activeReport;
 if(!r){
  set('reportBody','<article class="panel">'+empty('report','还没有本机测试报告','完成一次功能验证后，可在这里选择基准版本并导出完整记录。',btn('goto-validation','前往功能验证','arrow','primary'))+'</article>');return
 }
 let body=statHTML(r);
 if(comparison){
  const c=comparison;
  body+=`<article class="panel"><div class="panelhead"><h2>${icon('switch')}${esc(c.Base)} → ${esc(c.Current)}</h2>${pill('P95　'+c.BaselineP95+' → '+c.CurrentP95+' ms')}</div>
  ${c.SettingMatches?'<p class="hint gap-bottom">两轮均成功读取 '+c.SettingMatches+' 项设置，'+(c.SettingChanges?.length||0)+' 项不同。</p>':''}
  ${c.SettingChanges?.length?table(['原厂设置','基准值','当前值'],c.SettingChanges.map(d=>[esc(d.Title),esc(d.Before),esc(d.After)])):''}
  ${[['结果变差',c.Regressed,'error'],['已改善',c.Improved,'good'],['本轮未覆盖',c.Uncovered,'warn'],['新增异常',c.NewIssues,'warn']].map(([label,arr,color])=>`<div class="compact-row">${pill(label,color)}<div class="grow break">${esc(arr?.join('、')||'无')}</div></div>`).join('')}<p class="hint gap-top">${esc(c.Context)}</p></article>`
 }
 if(r.Components?.length)body+='<article class="panel"><h2>原厂组件版本核对</h2>'+r.Components.map(v=>'<div class="line-top"><b>'+esc(v.Summary)+'</b><p class="hint">'+time(v.When,true)+' · '+esc(v.Source)+'</p></div>').join('')+'</article>';
 if(r.Setup)body+='<article class="panel">'+wrap('<h2>原厂设置快照</h2>',btn('report-settings','查看设置','sliders','small'))+'<p class="hint gap-top">最近读取 '+r.Setup.Count+' / 22 项　·　'+time(r.Setup.At,true)+'</p>'+(r.Changes||[]).map(t=>'<p class="line-top">'+esc(time(t.slice(0,20),true)+t.slice(20))+'</p>').join('')+'</article>';
 if(r.Visuals?.length)body+='<article class="panel"><h2 class="gap-bottom">屏幕比对</h2>'+table(['区域','左上角与尺寸','差异','结论'],r.Visuals.map(v=>[esc(v.Label||'未命名'),esc('('+v.X+', '+v.Y+') '+v.Width+' × '+v.Height),esc(v.Summary),badge(v.Status)]))+'</article>';
 body+=`<article class="panel"><div class="panelhead"><h2 class="break">${esc(r.Title)}</h2>${pill(r.Demo?'模拟演练':'USB 实机',r.Demo?'warn':'good')}</div><div class="grid">${dl([['版本标签',r.Device.ReportedVersion],['运行时标识',r.Device.RuntimeBanner],['卡内版本',r.P2?.Label],['测试端口',r.Device.Port+' · '+r.Device.Address+'h'],['电脑系统',r.Device.Host],['USB 驱动',r.Device.Driver],['关联文件',r.FileName]])}${dl([['开始于',time(r.Started,true)],['结束于',time(r.Ended,true)],['状态',r.Reason||'进行中快照'],['持续时间',elapsed(r.Elapsed)],['USB 接口',r.Device.USB],['USB 修订',r.Device.USBRevision]])}</div>
 <p class="hint line-top">导出包含 HTML、JSON、逐次采样、每分钟汇总和问题清单。对比时另有 comparison.json。版本标签由操作员填写。</p></article>`;
 body+=`<article class="panel"><div class="panelhead"><h2>功能结果</h2>${pill(r.Cases.filter(c=>c.Status==='pass').length+' / '+r.Cases.length+' 通过')}</div>`+
 table(['用例','方式','结论','观察或条件'],r.Cases.map(c=>[esc(c.ID+' · '+c.Name),esc(c.Method),badge(c.Status),esc(c.Detail||c.How)]))+'</article>';
 if(r.Issues.length)body+='<article class="panel"><div class="panelhead"><h2>异常详情</h2></div>'+eventRows(r.Issues)+'</article>';
 if(r.Logs)body+='<article class="panel"><div class="panelhead"><h2>附加日志</h2></div>'+logHTML(r.Logs)+'</article>';
 if(r.Notes?.length)body+='<article class="panel"><h2>复测备注</h2>'+r.Notes.map(n=>'<p class="gap-top break">'+esc(n)+'</p>').join('')+'</article>';
 set('reportBody',body);
}
function reportDownload(live=false){
 const id=live?bench?.Run?.ID:activeReport?.ID;if(!id)return;
 task('生成离线报告',async()=>{await api('bench/export',{ID:id,Base:!live&&comparison?pick('reportBase'):''},null,true);toast('报告包已交给浏览器保存')});
}

const tagRE=/^[A-Za-z0-9][A-Za-z0-9._+-]{0,14}$/;
const editRule='版本为 1–15 位字母数字及 . _ + -，首位须为字母或数字。';
const isFusion=()=>pkg?.Kind==='fusion';
function initPackage(){
 draft={};focusFile=pkg?.Files.find(f=>f.Path.endsWith('/SSTV.BIN'))?.Path||pkg?.Files[0].Path||'';
 $('fileSearch').value='';dirty=false;unsaved=false;
 for(const k of ['Version','Author','Notes'])$('meta'+k).value=pkg?.Meta[k]||'';
}
function replacePackage(p){
 pkg=p;initPackage();drawPackage();volumes=[];chosen='';lastWrite=null
}
function importBundle(file){
 if(!file)return;
 if(file.size>96*1024*1024||!/\.(zip|dat)$/i.test(file.name)){warn('请选择不超过 96 MiB 的 ZIP 或 DAT 文件。');return}
 const fn=()=>task('检查固件文件',async()=>{
   const p=await api('package/open',{},file);replacePackage(p);toast(p.Verified?'已完成包内容校验':'已识别文件，未取得可信匹配，写卡已锁定',!p.Verified);
 });
 if(dirty||unsaved)dialog('替换当前工作副本',callout('当前副本存在尚未导出的改动。替换后只保留原始文件。','warn'),'替换并导入',fn,{danger:true});else fn();
}
const metaDraft=()=>({Version:pick('metaVersion'),Author:pick('metaAuthor'),Notes:pick('metaNotes')});
function changed(){
 if(!pkg)return;
 const m=metaDraft();dirty=!!Object.keys(draft).length||Object.keys(m).some(k=>m[k]!==pkg.Meta[k]);
 show('dirtyLabel',dirty||unsaved);txt('dirtyLabel',dirty?'待应用':'尚未导出');
 txt('metaPreview',isFusion()?'电台中文标题预览　IC-705 Fusion '+(m.Version||'…')+' / SD 卡开发版':'仅编辑本地记录，DAT 内的固件版本保持 '+pkg.Firmware+'。');
 $('applyEdit').disabled=!dirty;pageActions()
}
function drawPackage(){
 show('noPackage',!pkg);show('loadedPackage',!!pkg);show('sampleButton',env.Demo);pageActions();if(!pkg)return;
 const p=pkg,fusion=isFusion();
 const note=p.StageAllowed?(fusion?'仅适用于已有 ShackBox 启动环境的卡。':'电脑端只写入原文件，需进一步确认地区。'):'该文件只可查看或登记，禁止写卡。';
 const text=p.Verified?'校验匹配':p.StageAllowed?'模拟包':'写卡锁定';
 set('pkgHeader',`<div class="panelhead"><h2 class="break">${icon('box')}${esc(p.Name)}</h2><div class="hstack">${pill(text,p.Verified?'good':'warn')+btn('close-package','关闭包','clear','small')}</div></div>`+
  `<div class="actions gap-bottom">${pill(fusion?'Fusion P2.4 SD':'Icom · '+p.Firmware+' · '+p.Region)}${pill(size(p.Bytes))}${pill(fusion?'48 个文件 · 42 个应用':'原始 DAT · 只读')}${fusion?pill('与 P2.4 基线不同 '+p.Changes+' 项',p.Changes?'warn':''):''}</div>`+
  callout(esc(p.Reference+'。'+note),p.Verified?'good':'warn')+
  `<details class="gap-top"><summary>导入文件 SHA-256</summary>${hashLine(p.SourceSHA256)}<p class="hint">校验值用于文件一致性检查，不表示 Icom 厂商签名认证。</p></details>`);
 txt('metaTitle',fusion?'Fusion 发布信息':'原厂文件项目记录');
 txt('versionLabel',fusion?'中文版本标题中的版本号':'本地项目版本号');
 txt('editTip',fusion?'应用版本和标题会写入新 SD 包内部。主程序、启动程序和应用代码不变。'+editRule:'JSON 记录绑定此 DAT 的校验值，下次打开同一文件后可载入。原厂 DAT、文件名和设备内部版本都不会被改写。');
 set('exportPkg',icon('download')+(fusion?'另存 SD 包 ZIP':'另存项目 JSON'));
 show('loadRecord',!fusion);show('batch',fusion);$('fileSearch').disabled=!fusion;
 $('fileSearch').placeholder=fusion?'搜索 SSTV、APP、LANG…':'原厂数据文件';
 changed();fileTable();fileDetail();
}
function fileTable(){
 if(!pkg)return;
 const q=pick('fileSearch').trim().toUpperCase();
 const files=pkg.Files.filter(f=>f.Path.toUpperCase().includes(q)||f.Kind.includes(q));
 txt('fileCount',files.length+' / '+pkg.Files.length);
 set('fileRows',`<div class="file-item head"><span>名称</span><span>版本</span><span>大小</span></div>`+
   (files.length?files.map(f=>`<button data-act="file" data-id="${esc(f.Path)}" class="file-item ${focusFile===f.Path?'selected':''}"><span>${icon(f.Kind==='应用'?'grid':f.Kind==='语言'?'pen':'lock')}${esc(f.Path.split('/').pop())}${draft[f.Path]?' *':f.Changed?' •':''}</span><span>${esc(draft[f.Path]||f.Version||'—')}</span><span>${size(f.Bytes)}</span></button>`).join(''):empty('search','未找到匹配文件')));
}
function fileDetail(){
 const f=pkg?.Files.find(i=>i.Path===focusFile);if(!f)return;
 const v=draft[f.Path]??f.Version;
 let body=wrap(`<h3>${esc(f.Path)}</h3>`,pill(f.Kind,f.Kind==='应用'?'good':''));
 if(f.Kind==='应用'){
    body+=`<div class="gap-top hstack"><label class="grow">应用内部版本<input id="appVersion" value="${esc(v)}" maxlength="15" autocomplete="off"></label>${btn('undo-file','还原这一项','back','small',!draft[f.Path])}</div><p class="hint gap-top">原值 ${esc(f.Version)}。只改此应用的版本字段并重算信息 CRC。</p>`;
 }else if(isFusion())body+='<p class="hint gap-top">'+(f.Kind==='语言'?'版本标题随发布信息变化。':'文件内容按 P2.4 基线锁定。')+'</p>';
 else body+=`<p class="gap-top">${esc(pkg.DataName)} · ${num(f.Bytes)} 字节。${pkg.Verified?'本地参考值匹配。':'型号与版本仅从文件名推断。'}</p>`;
 body+=`<details class="gap-top" ${isFusion()?'':'open'}><summary>内部信息与 SHA-256</summary><p class="hint">以下为已应用的工作副本数据。</p>${hashLine(f.SHA256)}${f.Load?dl([['装载地址',f.Load],['程序头 CRC',f.HeaderCRC],['数据 CRC',f.DataCRC],...(f.Flags?[['标志位',f.Flags],['应用信息 CRC',f.AppCRC]]:[])]):''}</details>`;
 $('fileDetail').innerHTML=body;
}
function batchDialog(){
 dialog('统一设置应用版本',fields('42 个应用的内部版本号','','batchTag','maxlength="15"')+
 callout('将替换所有应用的版本草稿。不会修改应用代码、主程序、启动程序或发布标题。')+'<p class="hint">'+editRule+'</p>',
 '应用到 42 个草稿',()=>{
   draft={};for(const f of pkg.Files)if(f.Kind==='应用'&&f.Version!==pick('batchTag'))draft[f.Path]=pick('batchTag');
   changed();fileTable();fileDetail();toast('已填入版本草稿，请核对后应用。')
 },{focus:'batchTag',check:()=>!tagRE.test(pick('batchTag'))?editRule:''});
}
async function applyEdit(){
 if(!dirty)return;
 const m=metaDraft();
 if(!tagRE.test(m.Version))throw Error(editRule);
 const inv=Object.entries(draft).find(([,v])=>!tagRE.test(v));
 if(inv)throw Error(inv[0]+'　'+editRule);
 pkg=await api('package/edit',{ID:pkg.ID,Meta:m,Versions:draft});
 draft={};dirty=false;unsaved=true;drawPackage()
}
function exportPkg(){
 task(isFusion()?'生成并校验新的 SD 发行包':'生成本地项目记录',async()=>{
  await applyEdit();await api('package/export',{ID:pkg.ID},null,true);unsaved=false;changed();toast(isFusion()?'新包已复核，已交给浏览器保存':'原厂 DAT 保持不变，已导出项目记录');
 });
}
function loadRecord(file){
 if(!file)return;
 task('核对原厂项目记录',async()=>{replacePackage(await api('package/record',{},file));toast('已匹配当前 DAT 并载入记录')});
}

function selectedCard(){return volumes.find(c=>c.ID===chosen)}
const sdLocked=()=>!env.Demo&&(radio.Connected||radio.Auto);
async function cardList(){
 const result=await api('card/list');volumes=result.Cards;backups=result.Backups;lastWrite=result.Last;
 if(!volumes.some(v=>v.ID===chosen)){
   const valid=volumes.filter(v=>v.State!=='invalid');chosen=valid.length===1?valid[0].ID:'';
 }
 if(view==='sd')renderCard();
 if(view==='setup')drawSetup();
}
function renderCard(){
 const c=selectedCard(),lock=sdLocked(),f=isFusion();
 const cards=volumes.map(v=>`<button class="vol ${chosen===v.ID?'selected':''}" data-act="volume" data-id="${esc(v.ID)}">
 ${wrap(`<strong>${esc(v.Drive+'　'+(v.Label||'可移动磁盘'))}</strong>`,pill(v.State==='invalid'?'不可用':v.Held?'需恢复':v.Demo?'模拟卡':v.FS,v.State==='invalid'?'error':v.Held||v.Demo?'warn':'good'))}
 <small>${esc(v.FS+' · '+v.Key+' · 可用 '+size(v.Free))}</small><span>${esc(v.Message)}</span></button>`).join('');
 $('cardWarning').innerHTML=lock?callout('请先断开串口并停止自动查找，电台正常关机后取卡。 '+btn('disconnect','停止连接','','small'),'warn'):
 env.Demo?callout('只会修改临时虚拟卡，不会访问真实读卡器。演练备份在退出后清除。','warn'):'';
 set('volumes',cards||empty('sd','未找到可移动卡','请正常关闭电台，用读卡器连接已由 IC-705 格式化的卡。固定磁盘和系统盘不会列出。'));
 let info='';
 if(c&&c.State!=='invalid'){
  if(pkg)info+=row('与工作副本内容匹配',c.Matched+' / '+pkg.Files.length);
  if(c.ExistingDAT?.length)info+=`<p class="hint break">卡内已有 DAT　${esc(c.ExistingDAT.join('、'))}</p>`;
 }
 set('cardInfo',info);
 let op=`<div class="panelhead"><h2>${icon('sd')}${pkg?(f?'更新 Fusion SD 程序':'准备原厂固件'):'选择固件包'}</h2>${btn('goto-package',pkg?'管理固件包':'打开固件包','box','link')}</div>`;
 if(pkg){
  op+=`<h3 class="break">${esc(pkg.Name)}</h3><div class="actions gap-top gap-bottom">${pill(f?'Fusion · '+pkg.Meta.Version:pkg.DataName)}${pill(size(pkg.Bytes))}${pill(pkg.Verified?'已校验':pkg.StageAllowed?'模拟包':'已锁定',pkg.Verified?'good':'warn')}</div>`;
  let reason='';
  if(!pkg.StageAllowed)reason='参考值未匹配，该文件禁止写卡。';
  else if(dirty)reason='固件编辑页还有未应用的草稿，请先确认工作副本。';
  else if(!c)reason='请先在上方选择一张目标卡。';
  else if(c.State==='invalid')reason=c.Message;
  else if(f&&!c.FusionMedia)reason=c.MediaNote;
  else if(f&&c.ExistingDAT?.length)reason='请先在备份后移走已有 DAT 或撤销相应写卡记录。';
  else if(f&&!['shackbox','fusion'].includes(c.State))reason='此卡没有可用的 ShackBox 环境。原厂 1.40 不能直接安装 P2.4 SD 包。';
  else if(!f&&!['stock','off'].includes(c.State))reason='请使用普通 IC-705 卡或已停用 SD 启动的卡。';
  else if(lock)reason='写卡前请停止连接。';
  if(!f){
   op+=`<label class="gap-bottom">实机销售版本<select id="region" ${reason?'disabled':''}>${opt('','尚未确认，请核对机型与地区')+opt('E','E · 出口版')+opt('J','J · 日本版')}</select></label>`;
  }
  op+=callout(esc(reason||(f?'仅更新已经成功冷启动过 ShackBox 的卡。个人相册和设置不在更新范围。':'将原始 DAT 放入卡内 IC-705 目录。后续升级仍要在电台屏幕上确认。')),reason?'warn':'info');
  op+=`<div class="gap-top">${btn('plan','预检文件与目标卡','checklist','primary full',!!reason,`data-id="${f?'install':'stage'}"`)}</div>`;
 }else op+='<p>支持官方 ZIP、DAT 和 Fusion P2.4 SD 包。选择后可核对文件、地区和写入位置。</p>';
 $('operation').innerHTML=op;
 const canToggle=c&&['off','fusion'].includes(c.State);
 const off=c?.State==='off';
 set('switchBoot',`<div class="panelhead"><h2>${icon('switch')}切换 SD 启动</h2>${canToggle?pill(off?'已停用':'已启用',off?'':'good'):pill('仅用于 P2.4')}</div>
 <p class="gap-bottom">只改名切换 BOOT.BIN 与 FUSBOOT.OFF。原厂启动路径必须仍可用，无法借此更改主机内部固件版本。</p>
 ${btn('plan',off?'检查并重新启用 Fusion':'检查并停用 SD 启动','back','',!canToggle||lock,`data-id="${off?'resume':'stock'}"`)}`);
 set('sdGuide',`<div class="panelhead"><h2>${icon('help')}${f?'开发版更新':'原厂更新'}步骤</h2></div>`+
  (f?'<ol class="steps"><li>确认目标电台已能从这张卡冷启动 ShackBox。</li><li>关闭电台，取卡并接入读卡器，核对更新清单。</li><li>备份、写入和复读全部完成后安全弹出。中断时先按原备份恢复。</li><li>装卡冷启动，核对应用版本并运行新一轮验证。</li></ol>':
  '<ol class="steps"><li>确认销售地区和原厂版本，保存设置。关机取卡，用读卡器写入。</li><li>安全弹出后关机插卡，稳定供电。打开 MENU → SET → SD Card → Firmware Update。</li><li>阅读提示，选择备份与正确 DAT，按住 YES 约一秒。更新期间切勿断电。</li><li>自动重启后核对 Version，再开始验证。</li></ol>')+
  btn('goto-help','详细说明与官方链接','link','link gap-top'));
 const local=backups.filter(b=>b.Volume===c?.Key);
 $('restoreList').innerHTML=`<div class="panelhead"><h2>${icon('back')}备份与撤销</h2>${pill(local.length+' 份')}</div><p class="hint">只列出该卡的记录。原厂写卡记录用于撤销文件复制。融合版备份可恢复更新前的 SD 程序。</p>`+
  (local.length?local.map(b=>`<div class="line-top"><b class="break">${esc(b.Label)}</b><p class="hint">${time(b.When,true)}</p><p class="hint mono break">${esc(b.ID)}</p>${btn('plan',['factory','stage'].includes(b.Action)?'预检撤销 DAT':b.Action==='provision'?'预检撤销制卡':'预检恢复备份','back','small gap-top',lock,`data-id="restore" data-backup="${esc(b.ID)}"`)}</div>`).join(''):'<p class="gap-top">暂无此卡的备份记录。</p>')+
  `<div class="line-top hint break">${esc(env.BackupHome)}</div>`;
 show('lastWrite',!!lastWrite);
 if(lastWrite)set('lastWrite',`<div class="panelhead"><h2>最近写卡结果</h2>${pill(lastWrite.Demo?'模拟完成':'已复读','good')}</div><strong>${esc(lastWrite.Title)}</strong><p>${esc(lastWrite.Message)}</p><p class="hint gap-top">${time(lastWrite.When,true)} · ${esc(lastWrite.Volume)} · 核验 ${lastWrite.Verified} 项</p><p class="hint break">${esc(lastWrite.BackupPath)}</p><div class="actions gap-top">${btn('save-receipt','导出凭据','download','small')+btn('post-flash','登记开机结果','checklist','small')}</div>`);
}
function planDialog(action,backupID,params={}){
 const c=selectedCard();if(!c)return;
 if(view==='sd'&&!env.Demo&&['install','resume'].includes(action)&&!params.CheckedBoot){
   dialog('确认本机启动条件',callout('卡里的程序文件无法证明电台支持 SD 冷启动。原厂 1.40 请从「安装与恢复」做首次检查。','warn')+checkBox('previousColdBoot','我已在同一台电台上验证过兼容的 ShackBox SD 冷启动。'),'继续预检',()=>planDialog(action,backupID,{CheckedBoot:true}),{check:()=>!flag('previousColdBoot')?'请先确认实机启动条件。':''});
   return;
 }
 const req={Action:action,VolumeID:c.ID,PackageID:pkg?.ID||'',BackupID:backupID||'',Region:pick('region'),...params};
 task('核对原文件和目标卡',async()=>{
   const p=await api('card/plan',req);
   if(p.Noop){dialog('文件已匹配',callout(esc(p.Notice+' '+p.Effect),'good'));return}
   const diff=table(['路径','操作','原 SHA 前缀','目标 SHA 前缀'],p.Changes.map(k=>[esc(k.Path),esc(!k.Old?'新增':!k.New?'移除':'替换'),esc(k.Old.slice(0,10)||'—'),esc(k.New.slice(0,10)||'—')]));
   const msg=`<div class="wrap-between"><b>${esc(p.Drive+' '+p.Label)}</b>${pill(p.Demo?'模拟卡':p.Volume,p.Demo?'warn':'')}</div>`+
     callout(esc(p.Notice),'warn')+'<p>'+esc(p.Effect)+'</p>'+
     (p.Factory?'<div class="factory-check"><strong>'+esc(p.Factory.Name)+'　·　'+size(p.Factory.Bytes)+'</strong>'+hashLine(p.Factory.SHA256)+'</div>':'')+
     dl([['目标文件数',String(p.Files)],['变动路径',String(p.Changes.length)],['估算写入',size(p.Need)],['电脑备份',p.BackupBytes?size(p.BackupBytes):'—']])+
     `<details><summary>展开变动清单 · ${p.Changes.length} 项</summary>${diff}</details>`+
     checkBox('checkCard','已核对目标卡、包版本和将要修改的文件。')+
     checkBox('checkReady',({provision:'这台电台已验证兼容 SD 冷启动。我已另存重要数据并保留可启动旧卡。',factory:'我已核对原厂来源和地区，备份设置，了解还要在电台上确认。',stage:'已核对原始来源与地区，电台已正常关机，设置有备份。',install:'这张卡已在目标电台成功冷启动过 ShackBox，且已另存重要数据。',stock:'已确认原厂启动路径仍然可用。',resume:'目标电台仍具备 ShackBox 启动环境。',restore:'已确认要恢复的备份与原卡相符，了解哪些文件会移除。'})[action])+
     fields('键入核对码 '+p.Phrase+'　·　5 分钟内有效','','phrase','maxlength="5" spellcheck="false"');
   dialog(p.Title,msg,p.Demo?'执行模拟操作':'确认写卡',()=>executePlan(p),{
     wide:true,danger:!p.Demo,check:()=>!flag('checkCard')||!flag('checkReady')?'请确认两项操作条件。':pick('phrase').trim().toUpperCase()!==p.Phrase?'核对码不匹配。':''
   });
 });
}
function executePlan(p){
 task('正在处理，请勿移除卡或退出',async()=>{
   try{
    lastWrite=await api('card/run',{ID:p.ID,Phrase:pick('phrase').trim().toUpperCase(),Confirm:true,Ready:true});
   }catch(e){try{await cardList()}catch{}throw e}
   const saved=lastWrite;
   if(['factory','stage','stock','restore'].includes(saved.Action))setupLock();
   if(['factory','stage'].includes(saved.Action))wizard.region='';
   try{await cardList()}catch{if(view==='setup')drawSetup();else renderCard()}
   const info=callout(esc(saved.Message),'good')+dl([['目标卡',saved.Volume],['校验项数',String(saved.Verified)],['变动项数',String(saved.Changes)],['电脑记录',saved.BackupID]])+
    (saved.BackupPath?`<p class="hint break">${esc(saved.BackupPath)}</p>`:'')+
    (saved.Verification?`<div class="line-top"><b>${esc(saved.Verification.RadioStatus)}</b><p>${esc(saved.Verification.Next)}</p></div>`:'');
   dialog(saved.Demo?'虚拟卡演练完成':'卡上文件已复读',info,'导出凭据',()=>saveJSON(saved,'IC705-Card.json'))
 });
}
function postFlash(){
 dialog('登记开机结果',callout('只记录电台屏幕上的观察结果。版本请在 SET → Others → Information → Version 核对，P2.4 应用版本在应用页核对。')+
  fields('屏幕显示的版本','','observed','maxlength="40"')+
  '<label>开机情况<select id="bootResult"><option>正常启动</option><option>异常，需排查</option><option>无法启动</option></select></label><label>现场记录<textarea rows="3" maxlength="400" id="bootNote"></textarea></label>',
  '保存开机记录',()=>{
    const v=pick('observed').trim();if(v){savedVersion=v;versionEntered=true}
    saveJSON({Time:new Date().toISOString(),Source:'操作员核对',ObservedVersion:v,Result:pick('bootResult'),Note:pick('bootNote'),CardReceipt:lastWrite},'IC705-Boot-Check.json');
    toast('已导出开机记录，版本标签将用于下一次验证。');
  },{check:()=>!pick('observed').trim()&&pick('bootResult')==='正常启动'?'请填写屏幕显示的版本。':''});
}

function switchDialog(){
 const target=!env.Demo;
 let content=callout(target?'进入隔离的模拟环境。程序会断开真实 USB 连接，只使用模拟电台和临时卡目录。':'将清理本次演练的虚拟卡、演练报告和备份。实机模式重新从未连接状态开始。',target?'info':'warn');
 if(bench?.Recording)content+='<p>切换会结束当前轮次。请先导出需要的演练报告。</p>';
 if(pkg)content+='<p>当前固件工作副本将关闭。请先导出需要保留的修改。</p>';
 dialog(target?'进入演练模式':'切换到实机模式',content,target?'进入演练':'切换到实机',()=>task('切换工作环境',async()=>{
   const state=await api('switch',{Demo:target,Confirm:true});reset(state);await refreshBench();go('monitor');
 }));
}
function endDialog(){
 dialog('结束本轮记录',`<p>本轮已采集 ${bench.Run.Cycles} 轮，其中 ${bench.Run.Drops} 次连接中断。结束后可在“测试报告”中与历史记录对比。</p>`,'结束并保存',()=>benchAction('end',{},'保存测试报告',()=>toast(env.Demo?'已保存至演练目录，请在退出前导出':'已保存在本机测试报告目录')));
}
async function action(k,b){
 const id=b.dataset.id;
 if(k.startsWith('goto-')){go(k.slice(5));return}
 if(k.startsWith('apps-')){await appAction(k,b);return}
 if(k.startsWith('setup-')){setupAction(k,b);return}
 switch(k){
 case 'accept':accept();break;
 case 'cancel':$('modal').close();confirmTask=null;break;
 case 'dismiss':show('alert',false);break;
 case 'copy':
   try{await navigator.clipboard.writeText(b.dataset.copy);toast('已复制校验值')}catch{dialog('复制校验值','<pre>'+esc(b.dataset.copy)+'</pre>')}
   break;
 case 'quit':
   dialog('退出 Station Desk',callout('退出会断开串口，结束本轮采集。尚未导出的副本和演练数据不会保留。','warn'),'退出软件',()=>task('正在退出',async()=>{
     await api('quit');fatal('已退出 Station Desk','本地连接已关闭。你可以关闭此窗口。');
   }));break;
 case 'versions':versionDialog();break;
 case 'screen-dialog':screenDialog();break;
 case 'pick-screen':$('visualFile'+id).click();break;
 case 'save-screen':saveCapture(Number(id));break;
 case 'promote':await screenAction('promote');break;
 case 'clear-screen':await screenAction('reset');break;
 case 'grab-screen':await screenAction('grab');break;
 case 'sample-visual':await screenAction('preset');break;
 case 'all-screen':screenArea(0,0,480,272);break;
 case 'check-screen':await screenAction('compare');break;
 case 'switch':switchDialog();break;
 case 'connect':connectDialog();break;
 case 'disconnect':confirmDisconnect();break;
 case 'settings':showSettings(radio.Setup);break;
 case 'report-settings':showSettings(activeReport?.Setup);break;
 case 'scan':radioAction('scan');break;
 case 'test':radioAction('test');break;
 case 'frames':showFrames();break;
 case 'setmode':setTarget(true);break;
 case 'setfreq':setTarget(false);break;
 case 'p2':consoleDialog();break;
 case 'label':benchAction('label',{Session:radio.Session},'读取 P2.4 卡内标题');break;
 case 'probe':benchAction('probe',{},'检查 DSP 接收状态');break;
 case 'unlink':benchAction('unlink');break;
 case 'start':startDialog();break;
 case 'end':endDialog();break;
 case 'save-run':benchAction('save');break;
 case 'case':caseDialog(id);break;
 case 'observe':targetDialog();break;
 case 'step':stepDialog();break;
 case 'cancel-panel':benchAction('cancel-panel');break;
 case 'add-note':caseDialog('M10');break;
 case 'fault':benchAction('simulate',{Fault:id},'注入模拟状态');break;
 case 'filter':
   filters[b.dataset.filter]=b.dataset.value;
   if(view==='events')renderEvents();else renderValidation();
   break;
 case 'save-events':saveJSON({Scope:filters.events,Demo:env.Demo,Time:new Date().toISOString(),Issues:events()},'IC705-Issues.json');break;
 case 'log-file':$('logInput').click();break;
 case 'log-card':logCard();break;
 case 'save-log':saveJSON(logData,'IC705-Log-Review.json');break;
 case 'attach-log':
   dialog('附加 SD 日志',callout('将日志摘要附到“'+esc(bench.Run.Title)+'”并替换此前的附件。它只作为排查线索，不改变本轮自动判定。'),'附加摘要',()=>benchAction('log-attach',{ID:bench.Run.ID},'保存日志摘要',()=>toast('日志摘要已附到报告')));break;
 case 'list':task('读取历史记录',listReports);break;
 case 'compare':{
  if(!pick('reportBase')){warn('请选择另一轮已完成测试作为对照基准。');return}
  task('比较两轮结果',async()=>{activeReport=await api('bench/read',{ID:pick('reportCurrent')});comparison=await api('bench/compare',{ID:activeReport.ID,Base:pick('reportBase')});drawReports()});break}
 case 'export-live':reportDownload(true);break;
 case 'export-report':reportDownload();break;
 case 'sample':task('载入演练文件',async()=>replacePackage(await api('package/sample')));break;
 case 'open-package':$('bundleInput').click();break;
 case 'close-package':{
   const close=()=>task('关闭文件',async()=>{await api('package/close');replacePackage(null)});
   if(dirty||unsaved)dialog('关闭工作副本',callout('尚未导出的改动将丢失。','warn'),'关闭',close,{danger:true});else close();
   break}
 case 'file':focusFile=id;fileTable();fileDetail();break;
 case 'undo-file':delete draft[focusFile];changed();fileTable();fileDetail();break;
 case 'batch':batchDialog();break;
 case 'edit':task('校验版本及内部信息',async()=>{await applyEdit();toast('工作副本已更新，请另存以保留改动。')});break;
 case 'inspect':task('导出文件清单',async()=>{await applyEdit();await api('package/report',{ID:pkg.ID},null,true)});break;
 case 'export-package':exportPkg();break;
 case 'load-record':$('recordInput').click();break;
 case 'card-list':task('重新扫描卡片',cardList);break;
 case 'volume':chosen=id;renderCard();break;
 case 'plan':planDialog(id,b.dataset.backup);break;
 case 'save-receipt':saveJSON(lastWrite,'IC705-Card.json');break;
 case 'post-flash':postFlash();break;
 }
}
document.addEventListener('click',e=>{
 const b=e.target.closest('button');
 if(!b||b.disabled||working||done)return;
 if(b.dataset.nav){go(b.dataset.nav);return}
 if(b.dataset.act)action(b.dataset.act,b).catch(e=>warn(e.message));
});
document.addEventListener('input',e=>{
 const id=e.target.id;
 if(['metaVersion','metaNotes','metaAuthor'].includes(id))changed();
 if(id==='fileSearch'){
  const q=e.target.value.trim().toUpperCase();
  if(q){const f=pkg.Files.find(x=>x.Path.toUpperCase().includes(q)||x.Kind.includes(q));if(f){focusFile=f.Path;fileDetail()}}
  fileTable();$('fileRows').scrollTop=0;
 }
 if(id==='appVersion'){
   const f=pkg.Files.find(x=>x.Path===focusFile);const t=e.target.value;
   if(t!==f.Version)draft[focusFile]=t;else delete draft[focusFile];
   fileTable();changed();disabled('undo-file',!Object.hasOwn(draft,focusFile));
 }
});
function fileHook(id,fn){
 $(id).addEventListener('change',()=>{const f=$(id).files[0];$(id).value='';if(f)fn(f)});
}
fileHook('bundleInput',importBundle);
fileHook('factoryInput',importFactory);
fileHook('recordInput',loadRecord);
fileHook('logInput',f=>task('解析 P2.4 设备日志',async()=>{logData=await api('bench/log-file',{},f);renderLogs();$('logContents').scrollIntoView()}));
$('port').onchange=()=>drawRadio();
$('reportCurrent').onchange=()=>task('载入报告',loadReport);
$('reportBase').onchange=()=>{comparison=null;drawReports()};
document.addEventListener('dragover',e=>{if(e.dataTransfer?.types.includes('Files')){e.preventDefault();if(view==='package')$('drop').classList.add('active')}});
document.addEventListener('dragleave',()=>$('drop').classList.remove('active'));
document.addEventListener('drop',e=>{
 e.preventDefault();$('drop').classList.remove('active');
 if(view!=='package'||$('modal').open||working)return;
 const files=e.dataTransfer?.files;
 if(files?.length===1)importBundle(files[0]);else toast('请每次选择一个文件。',true)
});
document.addEventListener('keydown',e=>{
 if(e.key==='Enter'&&e.target.id==='freq'){e.preventDefault();setTarget(false)}
 if(e.key==='Escape')show('toast',false);
});
window.addEventListener('pagehide',e=>{
 if(done||!env||!session||e.persisted)return;
 fetch('/api/detach',{method:'POST',headers:{'X-Station-Workspace':env.Workspace,'X-Station-Session':session,'Content-Type':'application/json'},body:'{}',credentials:'omit',cache:'no-store',keepalive:true}).catch(()=>{});
});
window.addEventListener('beforeunload',e=>{
 if(!done&&(dirty||unsaved||bench?.Recording||working)){e.preventDefault();e.returnValue=''}
});
async function launch(){
 for(const i of $$('i[data-icon]'))i.outerHTML=icon(i.dataset.icon);
 for(const b of $$('button[data-nav],#rail button'))b.title=b.textContent.trim();
 $('mode').innerHTML=['LSB','USB','AM','CW','RTTY','FM','WFM','CW-R','RTTY-R','DV'].map(m=>opt(m,m,m==='USB')).join('');
 if(!session){fatal('未取得本机启动会话','请双击 IC705-Station-Desk.exe 启动，或回到已打开的软件窗口。');return}
 try{
   reset(await api('status'));await refreshBench();go('monitor');pollID=setInterval(poll,1550);
 }catch(e){fatal('启动未完成','请重新打开软件。'+e.message)}
}
launch();

function targetDesc(c){
 return [c.Frequency?(c.Frequency/1e6).toFixed(6)+' MHz':'',c.Mode,c.Filter?'FIL'+c.Filter:''].filter(Boolean).join(' · ');
}
function drawPanelCheck(){
 const c=bench?.Run?.Target,watch=c?.Status==='running',locked=!radio.Connected||radio.Reading.TX;
 show('panelTest',bench?.Recording);
 if(!bench?.Recording)return;
 let html=`<div class="panelhead"><h2>${icon('fine')}实机响应</h2>${pill(watch?'观察中':'接收状态',watch?'good':'')}</div>`;
 if(watch){
   const left=Math.max(0,Math.ceil((Date.parse(c.Deadline)-Date.now())/1000));
   html+=`<h3>${esc(targetDesc(c))}</h3><p class="hint">请在电台面板操作。电脑只读核对，连续两次匹配即通过。</p><div class="line-top">${dl([['连续命中',c.Matches+' / 2'],['剩余',left+' 秒'],['实测',targetDesc(c.Last)]])}</div><div class="actions gap-top">${btn('cancel-panel','停止观察','','small')}${env.Demo?btn('fault','模拟面板到位','fine','small primary',false,'data-id="panel"'):''}</div>`
 }else{
   if(c)html+=`<div class="gap-bottom">${callout(esc(targetDesc(c)+' · '+c.Reason),c.Status==='pass'?'good':'info')}</div>`;
   html+='<p class="hint">面板检查只读。频率往返会在二次确认后改变接收频率。</p><div class="stack narrow gap-top">'+btn('observe','检查面板响应','monitor','full',locked)+btn('step','1 kHz 频率往返','switch','full',locked||!!radio.ControlGuard)+'</div>';
 }
 set('panelTest',html)
}
function targetDialog(){
 if(!radio.Connected||radio.Reading.TX||!bench.Recording){warn('请在接收状态开始一轮记录。');return}
 const rd=radio.Reading,id=bench.Run.ID,sessionID=radio.Session;
 const delta=(rd.Frequency%1e6<999000?1000:-1000);
 const preset=(rd.Frequency+delta)/1e6;
 const options=['USB','LSB','AM','CW','CW-R','RTTY','RTTY-R','FM','WFM','DV'];
 const req=()=>({ID:id,Session:sessionID,Previous:rd,Frequency:Math.round(Number(pick('targetHz').trim()||0)*1e6),Mode:pick('targetMode'),Filter:Number(pick('targetFil'))});
 dialog('观察前面板响应',dl([['当前读数',targetDesc(rd)]])+
   fields('目标频率 MHz，可留空',preset.toFixed(6),'targetHz','inputmode="decimal"')+
   `<div class="fields"><label>工作模式<select id="targetMode">${opt('','不限定')+options.map(m=>opt(m,m)).join('')}</select></label><label>滤波器<select id="targetFil">${opt(0,'不限定')+[1,2,3].map(n=>opt(n,'FIL'+n)).join('')}</select></label></div>`+
   callout('开始后请在 60 秒内用电台旋钮或触屏调到目标。软件只读，连续两次匹配才通过。建议关闭其他控制程序。'),
   '开始观察',()=>benchAction('panel',req(),'等待面板操作'),{
     check:()=>{
        const v=pick('targetHz').trim(),r=req();
        if(v&&(!/^\d{1,3}(\.\d{1,6})?$/.test(v)||!r.Frequency))return '请核对频率数值。';
        if(r.Filter&&!r.Mode)return '限定滤波器时请一并选择模式。';
        if((!r.Frequency||r.Frequency===rd.Frequency)&&(!r.Mode||r.Mode===rd.Mode)&&(!r.Filter||r.Filter===rd.Filter))return '请指定至少一个新的目标。';
     }
   });
}
function stepDialog(){
 if(!bench.Recording||!radio.Connected||radio.Reading.TX||bench.Run.Target?.Status==='running'){warn('请先连接电台并结束面板响应观察。');return}
 const rd=radio.Reading,id=bench.Run.ID,sessionID=radio.Session,old=rd.Frequency;
 const dirs=[1,-1].filter(n=>{
   const f=old+n*1000;
   return Math.floor(f/1e6)===Math.floor(old/1e6)&&((f>=30000&&f<2e8)||(f>=4e8&&f<=47e7))
 });
 if(!dirs.length){warn('该频率没有可测试的同 MHz 目标。');return}
 dialog('1 kHz 接收频率往返',dl([['当前频率',targetDesc(rd)]])+
  `<label>临时调谐目标<select id="stepDir">${dirs.map(n=>opt(n,(n>0?'+1':'−1')+' kHz　→　'+((old+n*1000)/1e6).toFixed(6)+' MHz')).join('')}</select></label>`+
  callout('发送两次频率设置。第一次回读符合预期且仍为 RX 时，尝试恢复原频率并复核。若状态有变化或通信中断将停止，可能需要手动调回。','warn')+
  checkBox('allowVFO','已确认单一接收 VFO，关闭扫描、分频及其他控制程序。测试期间不操作电台。')+
  checkBox('allowStep','同意临时调频及恢复操作。已记录原频率，将在结束后核对面板。'),
  '确认执行两次调频',()=>benchAction('step',{ID:id,Session:sessionID,Previous:rd,Direction:Number(pick('stepDir')),Confirm:true,VFO:true},'核对并恢复接收频率',()=>{
    const x=bench.Run.Excursions.at(-1),okay=x.Status==='pass';
    dialog(okay?'频率往返通过':'请立即核对电台',callout(esc(x.Note),okay?'good':'error')+
     dl([['原频率',num(x.Original)+' Hz'],['目标频率',num(x.Target)+' Hz'],['最终回读',x.Final.Frequency?num(x.Final.Frequency)+' Hz':'未知']])+
     (x.Checks||[]).map(t=>`<div class="frame">→ ${esc(t.Request)}<br>← ${esc(t.Reply||'无回包')}</div>`).join(''));
  }),{check:()=>!flag('allowVFO')||!flag('allowStep')?'请确认测试条件和两次调频操作。':''});
}


// The radio and imported captures never leave the loopback session.
let screenPair=[null,null];
function screenDialog(){
 const slot=(i,t)=>`<div><div class="wrap-between"><b>${t}</b><div class="actions">
 ${btn('pick-screen','导入','folder','small',false,'data-id="'+i+'"')}${btn('save-screen','另存 PNG','download','small',true,'data-id="'+i+'"')}</div>
 <input hidden type="file" id="visualFile${i}" accept=".png,.bmp"></div>
 <div class="screen-pane"><canvas id="canvas${i}" width="480" height="272" aria-label="${t}"></canvas><span id="emptyShot${i}">480 × 272　PNG / BMP</span></div>
 <div class="hint mono" id="legend${i}"></div></div>`;
 const attached=bench?.Run;
 dialog('屏幕比对',`<div id="screensForm">
 <div class="wrap-between"><p class="hint grow">导入同一界面的两张原始截图。可在画面上拖选要检查的区域。</p>
 <div class="actions">${env.Demo?btn('sample-visual','载入演练样例','lab','small'):''}${btn('grab-screen',env.Demo?'抓取演练图':'抓取 P2.4 画面','monitor','small',!radio.P2||radio.Reading.TX)}</div></div>
 <div class="screen-grid">${slot(0,'基准画面')+slot(1,'待测画面')}</div>
 <div class="wrap-between"><div class="actions">${btn('promote','待测图设为基准','back','small',true)}${btn('clear-screen','清空画面','clear','small')+btn('all-screen','全屏区域','','small')}</div><span class="hint">左上角为 (0, 0)　·　单位为像素</span></div>
 <div class="screen-settings">${[['起点 X','X',0,479],['起点 Y','Y',0,271],['宽度','Width',480,480],['高度','Height',272,272],['容差 %','Limit',1,100]].map(([n,k,d,m])=>fields(n,d,'vis'+k,'type="number" min="'+(k==='Width'||k==='Height'?1:0)+'" max="'+m+'" step="'+(k==='Limit'?'0.01':'1')+'"')).join('')}
 ${fields('区域说明（选填）','','visLabel','maxlength="48" placeholder="如 频率输入按键"')}</div>
 <div class="wrap-between">${attached?checkBox('attachScreen','将结果附到本轮报告 · '+attached.Title):'<span class="hint">可独立比对。开始一轮验证后，可将结果附到报告。</span>'}
 ${btn('check-screen','比对画面','checklist','primary',true)}</div>
 <div id="visualResult" aria-live="polite"></div>
 <p class="hint">每个像素任一 RGB 通道相差超过 16 计为变化。比例超出容差时提示复查。报告只存结果和像素校验值，原图可另存。退出或切换环境后清空画面。</p>
 <p class="hint">${env.Demo?'演练图案仅供检查比对流程。':'原厂请打开 SET → Function → Screen Capture [POWER] Switch，短按电源键截图，再从卡内 IC-705 / Capture 导入。抓取只在已确认的 P2.4 诊断口可用。'}</p>
 </div>`,'',null,{wide:true});
 $('screensForm').dataset.run=attached?.ID||'';
 for(let i=0;i<2;i++){
  fileHook('visualFile'+i,f=>screenAction(i?'current':'base',f));
  const cv=$('canvas'+i);
  const pos=e=>{const r=cv.getBoundingClientRect();return [Math.max(0,Math.min(479,Math.floor((e.clientX-r.left)*480/r.width))),Math.max(0,Math.min(271,Math.floor((e.clientY-r.top)*272/r.height)))]};
  let origin=null;
  cv.onpointerdown=e=>{
    if(working||e.button!==0||!screenPair[i])return;
    origin=pos(e);cv.setPointerCapture(e.pointerId)
  };
  cv.onpointermove=e=>{
   if(!origin||!cv.hasPointerCapture(e.pointerId))return;
   const [x,y]=pos(e),[a,b]=origin;
   screenArea(Math.min(x,a),Math.min(y,b),Math.abs(x-a)+1,Math.abs(y-b)+1);
  };
  cv.onlostpointercapture=()=>{origin=null}
 }
 $('screensForm').oninput=e=>{if(e.target.id?.startsWith('vis')){txt('visualResult','');paintScreen()}};
 screenAction('view');
}
function screenArea(x,y,w,h){
 ['X','Y','Width','Height'].forEach((k,i)=>$('vis'+k).value=[x,y,w,h][i]);
 txt('visualResult','');paintScreen()
}
function screenValues(){
 return ['X','Y','Width','Height','Limit'].map(k=>$('vis'+k).valueAsNumber);
}
function paintScreen(){
 const [x,y,w,h]=screenValues();
 for(let i=0;i<2;i++){
  const cv=$('canvas'+i);
  if(!cv)continue;
  const ctx=cv.getContext('2d');
  ctx.clearRect(0,0,480,272);
  if(!cv.img||!cv.img.complete||!cv.img.naturalWidth)continue;
  ctx.drawImage(cv.img,0,0);
  if(![x,y,w,h].every(Number.isFinite)||w<1||h<1||x+w>480||y+h>272||x<0||y<0||(w===480&&h===272))continue;
  ctx.save();ctx.fillStyle='#061b3390';ctx.beginPath();ctx.rect(0,0,480,272);ctx.rect(x,y,w,h);ctx.fill('evenodd');
  ctx.lineWidth=2;ctx.strokeStyle='#fff';ctx.strokeRect(x,y,w,h);
  ctx.strokeStyle='#136b67';ctx.setLineDash([5,4]);ctx.strokeRect(x,y,w,h);ctx.restore()
 }
}
function refreshScreen(pair){
 screenPair=pair;
 for(let i=0;i<2;i++){
   const c=pair[i],cv=$('canvas'+i);
   show('emptyShot'+i,!c);
   txt('legend'+i,c?c.Source+'　'+time(c.At)+' · '+c.SHA.slice(0,12):'尚未选择');
   cv.img=null;
   if(c){const im=new Image();cv.img=im;im.onload=paintScreen;im.src='data:image/png;base64,'+c.PNG}
   document.querySelector('#screensForm [data-act="save-screen"][data-id="'+i+'"]').disabled=!c
 }
 disabled('promote',!pair[1]);disabled('check-screen',!pair[0]||!pair[1]);
 txt('visualResult','');paintScreen()
}
async function screenAction(kind,file=null){
 if(working||done||!$('modal').open)return;
 const box=$('screensForm'),result=$('visualResult');
 if(!box)return;
 working=true;
 const token=radio.Session;
 box.setAttribute('aria-busy','true');
 show('modalError',false);
 txt('visualResult',kind==='grab'?'正在读取画面，请保持连接…':'');
 try{
  if(file?.size>2097152)throw new Error('单张图不能超过 2 MiB');
  let req={};
  if(kind==='grab')req={Session:token,Confirm:true};
  if(kind==='compare'){
   const [X,Y,Width,Height,limit]=screenValues();
   if(![X,Y,Width,Height].every(Number.isInteger)||!Number.isFinite(limit)||limit<0||limit>100||!$('visLimit').checkValidity())throw new Error('请填写整数坐标和宽高。容差允许 0 到 100，最多两位小数。');
   req={ID:flag('attachScreen')?box.dataset.run:'',Base:screenPair[0].SHA,Current:screenPair[1].SHA,Label:pick('visLabel'),X,Y,Width,Height,LimitBP:Math.round(limit*100)};
  }
  const value=await api('bench/screen-'+kind,req,file);
  if(!box.isConnected||!$('modal').open)return;
  if(kind==='compare'){
    result.innerHTML=callout('<b>'+esc(value.Summary)+'</b><br>差异范围　'+esc(value.Bounds)+'　·　'+(value.Status==='pass'?'在容差内':'请复查')+(req.ID?'　·　已附到本轮':''),value.Status==='pass'?'good':'warn');
    if(req.ID)await refreshBench();
    result.scrollIntoView({block:'nearest'});
  }else refreshScreen(value)
 }catch(e){
  if(box.isConnected&&$('modal').open){txt('visualResult','');txt('modalError',e.message||String(e));show('modalError');$('modalError').scrollIntoView({block:'nearest'})}
 }finally{box.removeAttribute('aria-busy');working=false}
}
function saveCapture(i){
 const c=screenPair[i];if(!c)return;
 const bytes=Uint8Array.from(atob(c.PNG),v=>v.charCodeAt(0));
 saveBlob(new Blob([bytes],{type:'image/png'}),'IC705-'+(i?'current':'baseline')+'-'+c.SHA.slice(0,12)+'.png')
}

function drawSettings(){
 const s=radio.Setup;
 show('settingsPanel',!!s);if(!s)return;
 set('settingsPanel',`<div class="panelhead"><h2>${icon('sliders')}原厂设置快照</h2><span class="quiet">${time(s.At)} · ${s.Count} / 22 项</span></div>
 <div class="wrap-between"><div class="actions">${pill(s.Safe===3?'USB 键控均已关闭':'请检查 USB 键控',s.Safe===3?'good':'warn','shield')}
 ${s.Values.filter(v=>v.OK&&['DATA 调制源','USB 输出源','截图格式'].includes(v.Title)).map(v=>pill(v.Title+' · '+v.Value)).join('')}</div>
 ${btn('settings','查看全部设置','sliders','small')}</div><p class="hint gap-top">约每分钟在接收时自动读取。可通过“只读自检”立即更新，升级前后差异会列在测试报告中。</p>`)
}
function showSettings(s){
 if(!s)return;
 const rows=s.Values.map(v=>[esc(v.Title),v.OK?pill(v.Value,v.Guard?(v.Raw===0?'good':'error'):''):esc(v.Problem),'<code>'+esc(v.Code)+'</code>']);
 dialog('原厂设置快照',wrap(pill('只读 · '+s.Count+' / 22 项','good'),'<span class="hint">'+time(s.At,true)+'</span>')+
 '<div class="setting-list">'+table(['设置项','读取结果','CI-V 查询'],rows)+'</div><p class="hint">按 CI-V 公开指令表读取。功率上限是配置值，不能代替实际功率测量。两轮只对比均有有效回包的项目。</p>',
 '导出快照',()=>saveJSON({Demo:env.Demo,Settings:s},'IC705-Settings.json'),{wide:true})
}
function traceContext(f){
 if(!f.Before?.length&&!f.Following?.length)return '';
 const series=a=>(a||[]).map(v=>[time(v.At),v.Online?(v.TX?'TX':'RX'):'离线',v.Online?esc((v.Frequency/1e6).toFixed(6)+' · '+v.Mode):'—',v.Online?esc(v.Signal+' / '+v.LongestMS):'—']);
 return '<div class="gap-top">'+table(['时间','状态','MHz / 模式','S / ms'],[...series(f.Before),[time(f.First),pill('首次','warn'),'记录异常',''],...series(f.Following)])+'</div>'
}
function versionDialog(){
 const id=bench?.Run?.ID||'';
 const names=['Main CPU','Sub CPU','DSP Program','DSP Data','FPGA','DV DSP','GPS','Bluetooth','WLAN'];
 const tgt=view==='setup'?(chosenFactory()?.Version||wizard.version?.Target||'1.40'):(pkg?.Firmware==='1.41'||savedVersion==='1.41'?'1.41':'1.40');
 dialog('原厂组件版本核对',callout('在电台打开 SET → Others → Information → Version。请按屏幕录入，未知项留空。CI-V 不提供这些版本值。')+
 '<label>对照 Icom 公布的版本<select id="versionTarget">'+['1.40','1.41'].map(v=>opt(v,'IC-705 · '+v,v===tgt)).join('')+'</select></label>'+
 '<div class="version-fields">'+names.map((n,i)=>fields(n,'','vs'+i,'maxlength="48" autocomplete="off" placeholder="未录入"')).join('')+'</div>'+
 (id?checkBox('saveVs','附到本轮验证 · '+bench.Run.Title):'<p class="hint">可单独导出记录。开始一轮验证后，也可附到本轮。</p>'),
 '核对版本',()=>{
   const q={ID:flag('saveVs')?id:'',Target:pick('versionTarget'),Observed:names.map((n,i)=>pick('vs'+i).trim())};
   task('核对原厂版本信息',async()=>{
    const v=await api('bench/versions',q);
    wizard.version=v;if(view==='setup')drawSetup();
    if(q.Observed[0]&&!radio.P2){savedVersion=q.Observed[0];versionEntered=true}
    await refreshBench();
    dialog('原厂版本核对结果',callout(esc(v.Summary)+(q.ID?' · 已附到本轮':''),v.Status==='pass'?'good':v.Status==='warn'?'warn':'info')+
     '<div class="setting-list">'+table(['组件','官方参考','实际录入','状态'],v.Fields.map(f=>[esc(f.Name),esc(f.Expected),esc(f.Observed||'—'),badge(f.Status)]))+
     '</div><p class="hint">蓝牙芯片随出厂批次可能不同。以上由人工录入后自动核对，请以本机和所在地区官方说明为准。</p>',
     '另存记录',()=>saveJSON({Demo:env.Demo,Result:v},'IC705-Versions.json'),{wide:true});
   })
 },{wide:true,check:()=>!names.some((n,i)=>pick('vs'+i).trim())?'请先录入电台版本。':names.some((n,i)=>!/^[0-9A-Za-z._+-]*$/.test(pick('vs'+i).trim()))?'请按屏幕输入版本号，未知值留空。':''})
}
