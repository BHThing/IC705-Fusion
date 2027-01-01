'use strict';
// A single UI shared by the Windows application and its isolated offline preview.
let appPin='',appData=null,appEpoch=0,appChosen='',appFilter='missing',appOldLock=null,appTrouble='',appSample='two';
function resetAppWatch(){
 appPin='';appData=null;appEpoch++;appChosen='';appFilter='missing';appOldLock=null;appTrouble='';appSample='two';
}
function appLockChanged(){return env&&radio&&sdLocked()!==appOldLock}
function appCards(){
 return (appData?.Cards||[]).filter(c=>!c.Demo||c.ID==='SIM-3'||c.State==='complete'||c.State==='missing')
}
function appLabel(c){return c.Drive+'　'+(c.Label||'可移动磁盘')}
function appReady(c){return c?.State==='missing'&&!!c.Ticket&&c.Core===6&&c.Missing.length>0&&c.Apps+c.Missing.length===42}
function appTitle(name){return env.AppCatalog[name]?.Title||name.replace(/\.BIN$/i,'')}
function appMissingLine(c,max=3){
 const m=c.Missing;
 return m.slice(0,max).map(appTitle).join('、')+(m.length>max?' 等 '+m.length+' 项':'')
}
function appApplyButton(c,compact=false){
 const locked=sdLocked()||!!appData?.Scanning||!!appTrouble;
 return btn('apps-fill','一键补齐 '+c.Missing.length+' 个应用','download',compact?'primary small':'primary',locked,
    'data-volume="'+esc(c.ID)+'" data-ticket="'+esc(c.Ticket)+'" aria-label="补齐 '+esc(c.Drive)+' 缺失的 '+c.Missing.length+' 个应用"')
}
function appSetData(data){
 appData=data;appTrouble='';
 const cards=appCards();
 const sorted=cards.slice().sort((x,y)=>appRank(x)-appRank(y));
 const current=cards.find(c=>c.ID===appChosen);
 if(!current)appPin='';
 if(!current||(!appPin&&!appReady(current)&&sorted.length&&appReady(sorted[0])&&appData.Last?.VolumeID!==appChosen)){
   appChosen=sorted[0]?.ID||'';appFilter='missing'
 }
 drawAppWatch()
}
function appRank(c){return ({missing:0,complete:1,blocked:2,error:3,other:4})[c.State]??5}
async function refreshAppWatch(){
 if(!env||done)return;
 const key=env.Workspace,n=++appEpoch;
 try{
  const fresh=await api('apps/status');
  if(key===env.Workspace&&appEpoch===n)appSetData(fresh)
 }catch(e){
  if(key===env?.Workspace&&appEpoch===n&&!done){appTrouble='读卡器状态暂时不可用，请重新检测';drawAppWatch()}
 }
}
function appBannerHTML(cards){
 const ready=cards.filter(appReady),broken=cards.filter(c=>c.State==='blocked'||c.State==='error');
 const good=cards.filter(c=>c.State==='complete'),issues=broken.filter(c=>c.Core===6||c.Issues.length);
 const showIt=view!=='apps'&&!!appData&&!appData.Scanning&&!appTrouble&&
   (ready.length||issues.length||good.length);
 const n=ready.reduce((v,c)=>v+c.Missing.length,0);
 show('appsBadge',!!n);txt('appsBadge',n);
 show('appsBanner',!!showIt);
 if(!showIt){set('appsBanner','');return}
 const one=ready.length===1?ready[0]:null;
 const title=one?appLabel(one)+' · 缺少 '+n+' 个应用':n?ready.length+' 张卡需补齐 · 共缺 '+n+' 个应用':
   issues.length?'发现需要核对的 SD 卡':(good.length===1?appLabel(good[0]):good.length+' 张卡')+' · 应用齐全';
 const hint=one?appMissingLine(one)+'　·　系统 6/6 已匹配':n?'按盘符核对各卡的缺失清单。':
   issues.length?'请核对文件、版本或介质状态。':'Fusion P2.6　·　42/42 个应用和 6/6 个系统文件已校验';
 set('appsBanner','<div class="app-banner">'+icon('sd')+'<div class="grow"><strong>'+esc(title)+'</strong><p>'+esc(hint)+'</p></div><div class="actions">'+
 btn('goto-apps','查看详情','','small')+(one&&!sdLocked()?appApplyButton(one,true):'')+'</div></div>')
}
function appStateLabel(c){
 return ({missing:'缺 '+c.Missing.length+' 项',complete:'完整',blocked:'需核对',other:'未匹配',error:'读取失败'})[c.State]||'检测中'
}
function appVolumeList(cards){
 if(cards.length<2)return '';
 return '<div class="app-vols" aria-label="选择 SD 卡">'+cards.map(c=>
  '<button class="app-vol" data-act="apps-select" data-volume="'+esc(c.ID)+'" aria-pressed="'+(c.ID===appChosen)+'">'+icon('sd')+
   '<span>'+esc(appLabel(c))+'</span>'+pill(appStateLabel(c),appReady(c)?'warn':c.State==='complete'?'good':'')+'</button>').join('')+'</div>'
}
function appDemoControls(){
 if(!env.Demo)return '';
 const inserted=appData?.DemoInserted;
 return '<div class="app-demo">'+icon('lab')+'<div class="grow"><strong>读卡器演练</strong><p>仅使用临时模拟卡，不接触真实设备。</p></div>'+
  (inserted?btn('apps-eject','弹出模拟卡','exit','small'):
  '<label>测试情形<select id="appSample">'+[['two','缺 RTTY 和 ACARS'],['empty','缺少全部应用'],['changed','已有文件不匹配']].map(([k,v])=>opt(k,v,appSample===k)).join('')+'</select></label>'+
   btn('apps-insert','插入模拟卡','sd','small'))+'</div>'
}
function appEmpty(){
 return '<article class="panel app-empty">'+
   '<div class="app-empty-icon">'+icon('sd')+'</div><h2>'+(appData?.Scanning||!appData?'正在检测读卡器':'等待插入 SD 卡')+'</h2>'+
   '<p>'+(env.Demo?'点上方「插入模拟卡」体验自动检测和一键补齐。':'电台正常关机后取卡，插入电脑的 SD 读卡器。保持 Station Desk 运行即可自动检测。')+'</p>'+
   '<div class="app-path">'+icon('folder')+'IC-705 / APPS / *.BIN</div><small>仅识别 Windows 标为可移动的磁盘　·　Fusion P2.6　·　FAT32</small></article>'
}
function appCount(c){
 const matched=c.Core+c.Apps;
 const title=c.State==='complete'?'应用已齐全':appReady(c)?'发现 '+c.Missing.length+' 个缺失应用':appStateLabel(c);
 const label=c.Core===6?(matched+'/48'):'—';
 const names=appReady(c)?appMissingLine(c,4):c.State==='complete'?'可以安全弹出，再插入复核。':c.Note;
 const meta=[c.FS,c.Key,'可用 '+size(c.Free)].filter(Boolean).join('　·　');
 const iconType=c.State==='complete'?'success':appReady(c)?'grid':'warn';
 return '<article class="panel app-primary"><div class="app-card-head"><span class="app-sd">'+icon('sd')+'</span>'+
  '<div class="grow"><h2>'+esc(appLabel(c))+'</h2><p>'+esc(meta)+'</p></div>'+pill(c.Demo?'虚拟卡':'可移动磁盘','', 'drive')+'</div>'+
  '<div class="app-focus"><div><div class="app-eyebrow">'+icon(iconType)+(c.Core===6?'':' 目标 ·')+' FUSION P2.6</div>'+
  '<h3>'+esc(title)+'</h3><p>'+esc(names)+'</p></div>'+
  (appReady(c)?appApplyButton(c):c.State==='complete'?pill('已通过','good','success'):btn('goto-setup','安装与恢复','arrow'))+'</div>'+
  (c.Core===6?
  '<div class="app-metric"><span>应用 <b>'+c.Apps+'/42</b></span><span>系统 <b>'+c.Core+'/6</b></span><span>匹配 <b>'+label+'</b></span></div>'+
  '<progress class="app-progress" value="'+matched+'" max="48" aria-label="匹配文件数"></progress>':'')+
  '<div class="app-sub"><small>检测时间　'+esc(time(c.Checked,true))+'</small><small>'+(appReady(c)?'将新增 '+size(c.Need):'只读核对')+'</small></div></article>'
}
function appFileList(c){
 if(c.Core!==6){
   if(!c.Issues.length)return '';
   return '<article class="panel"><div class="panelhead"><h2>'+icon('warn')+'未匹配的系统文件</h2></div>'+c.Issues.map(f=>'<div class="app-path">'+esc(f)+'</div>').join('')+'</article>'
 }
 if(!['missing','complete'].includes(c.State)&&c.Apps+c.Missing.length+c.Issues.length!==42)return '';
 const names=Object.keys(env.AppCatalog).sort();
 const changed=c.Issues.map(s=>s.split('/').pop());
 const n=c.Missing.length+changed.length;
 const filter=n?appFilter:'all';
 const shown=filter==='all'?names:names.filter(s=>c.Missing.includes(s)||changed.includes(s));
 const chips=n?'<div class="app-filter">'+[['missing','待处理 '+n],['all','全部 42']].map(([k,label])=>
   '<button class="small" data-act="apps-filter" data-filter="'+k+'" aria-pressed="'+(k===filter)+'">'+label+'</button>').join('')+'</div>':'';
 return '<article class="panel app-list"><div class="panelhead"><h2>'+icon('grid')+'应用清单</h2>'+chips+'</div>'+
  '<div class="app-files">'+shown.map(file=>{
    const absent=c.Missing.includes(file),bad=changed.includes(file);
    const meta=env.AppCatalog[file];
    return '<div class="app-item"><span class="app-file-icon '+(absent?'missing':bad?'error':'')+'">'+icon(bad?'warn':absent?'download':'check')+'</span><div class="grow"><strong>'+esc(appTitle(file))+'</strong><code>'+esc(file)+'</code></div>'+
      '<span class="app-file-state">'+pill(absent?'缺失':bad?'不匹配':'已校验',absent?'warn':bad?'fail':'good')+'<small>'+size(meta.Bytes)+'</small></span></div>'
  }).join('')+'</div></article>'
}
function appHelpPanel(c){
 return '<aside class="panel app-note"><h2>'+icon('shield')+'补件范围</h2>'+
 '<p>使用随附的 P2.6 原包，按 SHA-256 校验。</p>'+
 '<div class="app-path">'+icon('folder')+'IC-705 / APPS</div>'+
 '<ul><li>只新增缺少的 BIN 文件。</li><li>不改引导、主程序、设置或相册。</li><li>写入期间请勿拔卡。中断后可重新检测并继续补齐。</li></ul>'+
 '<p class="hint">若已有文件不匹配，请核对版本或自定义修改。补件不会覆盖它们。</p></aside>'
}
function appReceiptHTML(r){
 if(!r)return '';
 return '<article class="panel"><div class="panelhead"><h2>'+icon('report')+'上次补件'+(r.Demo?' · 演练':'')+'</h2>'+btn('apps-export','导出记录','download','small')+'</div>'+
   '<p>'+esc(r.Drive+'　'+(r.Label||'')+'　·　'+time(r.When,true))+'</p>'+callout(esc(r.Message),r.Verified?'good':'warn')+
   (r.Added?.length?'<details class="gap-top"><summary>已新增 '+r.Added.length+' 个文件</summary><code>'+esc(r.Added.join(' · '))+'</code></details>':'')+'</article>'
}
function drawAppWatch(){
 if(!env||!radio)return;
 const cards=appCards(),c=cards.find(v=>v.ID===appChosen)||cards[0];
 appOldLock=sdLocked();appBannerHTML(cards);
 if(view!=='apps')return;
 set('appsDemo',appDemoControls());
 let summary=appTrouble||appData?.Error||'';
 let top=summary?callout(esc(summary),'warn'):'';
 if(appOldLock)top+=callout('补件前先停止串口连接和自动查找，确认电台已正常关机取卡。 '+btn('disconnect','停止连接','','small'),'warn');
 if(appData?.Scanning&&cards.length)top+=callout('正在核对新插入的介质，请稍候。');
 set('appsSummary',top+appVolumeList(cards));
 set('appsPanel',c?'<div class="app-layout"><div class="stack">'+appCount(c)+appFileList(c)+'</div>'+appHelpPanel(c)+'</div>':appEmpty());
 set('appsRecord',appReceiptHTML(appData?.Last))
}
async function appAction(k,b){
 if(k==='apps-select'){
   appPin=appChosen=b.dataset.volume;appFilter='missing';drawAppWatch();return
 }
 if(k==='apps-filter'){appFilter=b.dataset.filter;drawAppWatch();return}
 if(k==='apps-export'){if(appData?.Last)saveJSON(appData.Last,'IC705-Apps-'+(env.Demo?'Demo-':'')+'P2.6.json');return}
 if(k==='apps-fill'){
   const v=appCards().find(c=>c.ID===b.dataset.volume&&c.Ticket===b.dataset.ticket);
   if(!appReady(v)||sdLocked()||appTrouble||appData.Scanning){warn('卡片状态已改变，请重新检测。');return}
   appEpoch++;appPin=appChosen=v.ID;appFilter='missing';go('apps');
   await task('正在补齐 '+v.Drive+' 的 '+v.Missing.length+' 个应用，请勿拔卡',async()=>{
    try{
     const fresh=await api('apps/repair',{VolumeID:v.ID,Ticket:v.Ticket});
     appSetData(fresh);
     if(fresh.Last?.Verified)toast(fresh.Last.Message)
    }catch(e){await refreshAppWatch();throw e}
   });return
 }
 if(k==='apps-rescan'){
   appEpoch++;await task('重新检测 SD 卡',async()=>appSetData(await api('apps/rescan')));return
 }
 if(k==='apps-insert'||k==='apps-eject'){
   if(!env.Demo)return;
   appEpoch++;const insert=k==='apps-insert';
   if(insert)appSample=pick('appSample')||'two';
   await task(insert?'准备模拟卡':'弹出模拟卡',async()=>{
    appSetData(await api('apps/demo',{Kind:insert?appSample:'eject'}))
   })
 }
}

