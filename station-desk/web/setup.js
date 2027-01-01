'use strict';
let wizard;
function resetSetup(){
 wizard={tab:'check',source:'',region:'',factory:'',ready:null,version:null,backedUp:'',compatible:false,confirmCard:'',lastCard:'',lock:false};
}
function chosenFactory(){return wizard.ready?.Factory.Items.find(x=>x.Valid&&x.Name===wizard.factory)}
function settingsKey(c){return c?c.ID+'-'+c.Settings.Stamp:''}
function chosenSource(){
 if(wizard.source==='work')return isFusion()&&pkg.Verified&&!dirty?'work':'';
 return wizard.ready?.IncludesP2?'pack':'';
}
function setupLock(){
 wizard.compatible=false;wizard.confirmCard='';
}
function bootConfirmed(){return !!chosen&&wizard.compatible&&wizard.confirmCard===chosen}
async function refreshSetup(){
 wizard.ready=await api('setup/status');
 if(!chosenFactory())wizard.factory='';
 if(!wizard.source)wizard.source=wizard.ready.IncludesP2?'pack':(isFusion()?'work':'');
 await cardList();
 if(view==='setup')drawSetup()
}
const officialURL=v=>v==='1.41'?'https://www.icomjapan.com/support/firmware_driver/4801/':'https://www.icomjapan.com/support/firmware_driver/4422/';
function officialLink(v='1.40'){
 return `<a target="_blank" rel="noopener noreferrer" href="${officialURL(v)}">Icom ${esc(v)} ${icon('link')}</a>`
}
function setupButton(t,title,ico='arrow',cl=''){
 return btn('setup-tab',title,ico,cl,false,`data-id="${t}"`)
}
function setupPanel(iconID,title,body,more=''){
 return `<article class="panel setup-box"><div class="panelhead"><h2>${icon(iconID)}${esc(title)}</h2>${more}</div>${body}</article>`
}
function setupStep(n,title,desc,action='',passed=false){
 return `<div class="setup-step ${passed?'done':''}"><span>${passed?icon('check'):n}</span><div class="grow"><h3>${esc(title)}</h3><p>${desc}</p></div>${action}</div>`
}
function setupIntro(ico,label,headline,description){
 return `<article class="panel dark setup-intro"><div class="intro-icon">${icon(ico)}</div><div class="grow"><div class="setup-label">${esc(label)}</div><h2>${esc(headline)}</h2><p>${description}</p></div></article>`
}
function selectMedia(c){
 const valid=c&&c.State!=='invalid';
 let body='';
 if(volumes.length){
  body=`<label class="sr-card">选择目标卡<select id="setupCard" aria-label="选择目标卡">${opt('','请选择一张卡',!chosen)+volumes.map(v=>opt(v.ID,v.Drive+'　'+(v.Label||'可移动磁盘')+' · '+v.FS,v.ID===chosen)).join('')}</select></label>`;
  if(c){
   body+=`<div class="media-details"><span class="mono">${esc(c.Key)}</span><span>${esc(size(c.Free))} 可用 / ${esc(c.Total?size(c.Total):'未知')}</span></div>`
    +`<p class="media-message ${!valid?'text-bad':''}">${esc(c.Message)}</p>`;
   if(c.ExistingDAT?.length)body+=`<p class="hint break">卡内 DAT　${esc(c.ExistingDAT.join('、'))}</p>`;
   if(c.Held)body+=btn('goto-sd','从电脑记录撤销中断的写入','back','link');
   else if(valid)body+=`<div class="gap-top">${btn('setup-audit','只读验卡','checklist','small',sdLocked())}</div>`;
  }
 }else{
  body=`<div class="setup-nomedia">${icon('drive')}<strong>等待读卡器</strong><p>先在电台保存设置。正常关机后取卡，接入电脑再扫描。</p>${btn('setup-refresh','重新扫描','refresh','small')}</div>`
 }
 return setupPanel('sd','目标 microSD',body,c?pill(c.State==='invalid'?'需检查':c.Demo?'虚拟卡':c.FS,c.State==='invalid'?'error':c.Demo?'warn':'good'):'')
}
function vaultControls(){
 let controls=env.Demo?btn('setup-sample','加入模拟恢复文件','plus','small'):btn('setup-import','导入原厂 ZIP / DAT','plus','small');
 if(pkg?.Kind==='stock'&&pkg.StageAllowed&&(!env.Demo||pkg.DataName==='DEMO140.dat'))controls+=btn('setup-save','保存已打开的 DAT','save','small');
 return `<div class="actions">${controls}</div>`
}
function setupVault(){
 const lib=wizard.ready?.Factory,items=lib?.Items||[],qty=items.filter(x=>x.Valid).length;
 let rows=items.map(f=>`<div class="vault-item"><div class="wrap-between"><b class="mono break">${esc(f.Name)}</b>${pill(f.Valid?(f.Demo?'模拟':'已复核'):'已锁定',f.Valid?'good':'error')}</div>${f.Valid?`<span class="hint">${esc(f.Version+' · '+f.Region+' · '+size(f.Bytes))}</span><details><summary>SHA-256</summary>${hashLine(f.SHA256)}</details>`:`<p class="text-bad">${esc(f.Issue)}</p>`}</div>`).join('');
 if(!rows)rows=`<p class="gap-bottom">${env.Demo?'可用模拟文件演练，不读取你的原厂固件。':'请从对应销售地区的 Icom 官网取得原包。导入后留在这台电脑，可多次使用。'}</p>`;
 if(wizard.ready?.FactoryIssue)rows+=callout(esc(wizard.ready.FactoryIssue),'error');
 const body=rows+vaultControls()+`<div class="vault-links">${officialLink()}${officialLink('1.41')}</div>`+
  `<details><summary>查看保存位置与校验依据</summary><p class="hint break">${esc(lib?.Home)}</p><p class="hint">核对原名、长度和社区 SHA-256，支持 1.40 E / J 与 1.41 E。请以官方来源为准，文件匹配不代表厂家签名验证。</p></details>`;
 return setupPanel('shield','原厂恢复库',body,pill(qty+' 份可用',qty?'good':''))
}
function beforeSetup(c){
 const s=c?.Settings,v=wizard.version,lib=wizard.ready?.Factory.Items.filter(x=>x.Valid)||[];
 const backup=!!c&&wizard.backedUp===settingsKey(c);
 let current=s?.Issue?esc(s.Issue):s?.Count?`找到 ${s.Count} 份 ICF，共 ${size(s.Bytes)}。${backup?'已生成副本，请确认下载已保存。':'可导出带 SHA-256 清单的 ZIP。'}`:'在电台用 SD Card → Save Setting 保存设置与存储频道。';
 const main=setupIntro('chip','IC-705   /   首次使用','原厂 1.40 可直接建立测试基准','原厂机不能直接启动 Fusion SD 包。本程序不改写受保护的机内装载器。保留当前系统即可进行备份和验证。');
 let tasks=setupStep('1','核对当前版本',v?esc(v.Summary):'打开 SET → Others → Information → Version，照录实机数值。',btn('versions',v?'重新核对':'核对版本','chip','small'),v?.Status==='pass')+
 setupStep('2','备份电台设置',current,btn('setup-settings',backup?'再次导出':'导出设置','download','small',!s?.Count||!!s.Issue||sdLocked()||c?.State==='invalid'),backup)+
 setupStep('3','保存原厂恢复文件',lib.length?`本机有 ${lib.length} 份已核对的文件。使用前仍要核对销售地区。`:'从官方取得原包后保存到本机，地区未确认时不写卡。',lib.length?setupButton('restore','查看恢复','back','small'):btn(env.Demo?'setup-sample':'setup-import',env.Demo?'加入模拟包':'导入原包','plus','small'),lib.length>0);
 return main+setupPanel('checklist','首次使用检查',tasks+`<div class="setup-foot"><p>设置副本不含相册、录音、通联记录。请另外备份整张卡。</p>${btn('goto-monitor','实机监测','monitor','primary small')}</div>`,pill('只读检查','good'))+
 setupPanel('help','什么时候能使用 P2.2？',`<p>只有同一台 IC-705 曾从兼容的 ShackBox 卡成功冷启动，才可制作备用卡或更新程序。CI-V 型号、原厂版本和卡上的文件均不能证明这一点。</p><div class="actions gap-top">${setupButton('fusion','查看 Fusion 条件','layers','small')}${setupButton('restore','查看原厂恢复','back','small')}</div>`)
}
function candidateReason(c){
 if(sdLocked())return '请停止串口连接和自动查找，电台正常关机后再取卡。';
 if(!c)return '请连接读卡器并选择目标卡。';
 if(c.State==='invalid')return c.Message;
 if(c.Held)return '发现未完成的写入，请先到「写卡与备份」撤销或恢复。';
 if(!c.FusionMedia)return c.MediaNote;
 if(c.ExistingDAT?.length)return '卡上有 DAT。请先另行备份并移走，或撤销对应写卡记录。';
 if(!bootConfirmed())return '仅限已验证过兼容 SD 冷启动的电台。原厂 1.40 请留在首次检查。';
 if(c.State!=='off'&&!chosenSource())return wizard.source==='work'&&dirty?'工作副本有未应用的修改，请先在编辑页应用。':'找不到完整的发行包，请解压完整版或在编辑页打开 P2.2 工作副本。';
 return ''
}
function fusionSetup(c){
 const ready=wizard.ready,full=!!ready?.IncludesP2,work=isFusion()&&pkg.Verified;
 const stock=c?.State==='stock',off=c?.State==='off',action=off?'resume':stock?'provision':'install';
 const reason=candidateReason(c);
 const label=off?'重新启用 Fusion':stock?'首次制作 P2.2 备用卡':c?'更新 Fusion SD 程序':'检查并写入 P2.2';
 let body=`<label>这台电台的启动条件<select id="setupBoot" ${!c?'disabled':''}>${opt('stock','原厂 1.40 或尚未确认',!bootConfirmed())}${opt('tested','已在本机验证 ShackBox SD 冷启动',bootConfirmed())}</select></label>`;
 if(!off){
  body+=`<label>程序来源<select id="setupSource">${!full&&!work?opt('','请在编辑页打开原始 P2.2 或工作副本',true):''}${opt('pack','随附 Fusion P2.2 · 48 个文件'+(full?'':'（未找到）'),wizard.source==='pack'&&full,!full)}${opt('work',work?'当前工作副本 · '+pkg.Meta.Version:'当前工作副本（未打开）',wizard.source==='work'&&work,!work)}</select></label>`;
  body+=`<div class="wrap-between setup-detail"><span class="hint">${esc(wizard.source==='work'&&work?(pkg.Name+' · '+size(pkg.Bytes)):full?'原始 P2.2 SD 包 · '+size(ready.P2Bytes):'需要完整发行包或工作副本')}</span>${btn('goto-package','打开工作副本','folder','link small')}</div>`
 }
 const info=off?'先复核已有程序和资源，再恢复启动文件名。':stock?'新卡须保留 IC-705 目录且没有同名程序。将先核对完整基线，启动文件最后生效。':'先在电脑备份本次涉及的程序文件，再更新并复读 48 项。保留照片与设置。';
 body+=callout(esc(reason||info),reason?'warn':'good');
 body+=`<div class="actions gap-top">${btn('setup-plan',label,'sd','primary full',!!reason,`data-id="${action}"`)}</div>`;
 return setupIntro('layers','FUSION P2.2   /   SD 开发版','只写入卡上的应用与资源','适用于已能通过 SD 启动 ShackBox 的机器。请使用新 FAT32 卡，勿向 RAW 卡写入。仅更新卡上文件，机内原厂版本保留。')+
 setupPanel('box','写入 Fusion P2.2',body,pill('48 个文件'))+
 setupPanel('shield','制卡后检查',`<ol class="steps"><li>保留一张原本可用的卡。需使用本机适配的 FPGA 和校准资源，本包不提供替换文件。</li><li>确认 48 项校验完成后安全弹出。先关闭发射，断开 USB 与外接直流电源，在兼容环境下使用电池冷启动。</li><li>核对 P2.2 标题、中文和应用版本。若出现 TEST FPGA、校准异常或重启，请停用开发版并检查旧卡。</li></ol><div class="actions gap-top">${btn('goto-sd','查看备份与撤销','back','small')}${btn('goto-validation','功能验证','checklist','small')}</div>`)
}
function factoryReason(c){
 const f=chosenFactory();
 if(sdLocked())return '请停止串口连接和自动查找，电台正常关机后取卡。';
 if(!f)return '请先加入并选择来自 Icom 的原厂恢复文件。';
 if(!wizard.region)return '销售地区尚未确认，请核对机型铭牌与购买地区，必要时向经销商确认。';
 if(wizard.region!==f.Region)return '文件为 '+f.Region+' 版，与所选地区不符。禁止写卡。';
 if(!c)return '请在读卡器中选择目标卡。';
 if(!['stock','off','fusion'].includes(c.State))return '请使用普通 IC-705 卡或已识别的 P2.2 卡。其他启动卡请保留。';
 if(c.ExistingDAT?.length&&!(c.ExistingDAT.length===1&&c.ExistingDAT[0].toLowerCase()===f.Name.toLowerCase()))return '这张卡还含有其他 DAT。请先另行备份并移走，或使用独立卡。';
 return ''
}
function restoreSetup(c){
 const lib=wizard.ready?.Factory.Items.filter(x=>x.Valid)||[],f=chosenFactory(),reason=factoryReason(c),active=c?.State==='fusion',off=c?.State==='off';
 let body=`<div class="setup-choices"><label>原厂恢复文件<select id="setupFactory">${opt('',lib.length?'请选择原厂 DAT':'恢复库为空',!f)}${lib.map(x=>opt(x.Name,x.Name+' · '+x.Version+' '+x.Region,x.Name===wizard.factory)).join('')}</select></label>
 <label>实机销售地区<select id="setupRegion">${opt('','尚未确认',!wizard.region)}${opt('E','E · 出口版',wizard.region==='E')}${opt('J','J · 日本版',wizard.region==='J')}</select></label></div>`;
 const detail=active?'先备份并停用已识别的 P2.2 启动文件，再写入原厂 DAT 并复读。':'保留现有卡内容，只添加所选原厂 DAT 并复读。';
 body+=callout(esc(reason||detail),reason?'warn':'good');
 body+=`<button data-act="setup-plan" data-id="factory" class="primary full gap-top" ${reason?'disabled':''}>${icon('back')}一键准备原厂恢复卡</button>
 <p class="hint gap-top">已有原厂 1.40 且运行正常，无须重刷。是否允许同版本重装或降级，以电台和官方说明为准。</p>`;
 const temporary=active?'仅停用卡上 P2.2，以后优先使用可用的原厂入口。个人设置和相册不变。':off?'这张卡上的 P2.2 启动已停用。若机内原厂入口仍可用，下次冷启动将走原厂路径。':'如原厂启动入口完好，可正常关机后断开 USB 和直流电源，取出 SD 卡，用电池冷启动。';
 const toggle=active?btn('setup-plan','停用 P2.2 启动','switch','small',sdLocked(),'data-id="stock"'):off?setupButton('fusion','查看启用条件','switch','small'):'';
 return setupIntro('back','ICOM   /   原厂恢复','电脑准备恢复卡，电台确认更新','停用卡上的 P2.2 只改变启动选择。重新安装原厂系统，需要进入电台的 Firmware Update 菜单。')+
 setupPanel('shield','准备原厂恢复卡',body,pill('需机身确认','warn'))+
 setupPanel('switch','临时使用原厂系统',`<p>${esc(temporary)}</p>`+(toggle?`<div class="actions gap-top">${toggle}</div>`:''))+
 setupPanel('checklist','在电台上完成确认',`<ol class="steps"><li>提前备份设置与存储频道，充足电并保持供电稳定。安全弹出卡，关机插卡，进入原厂系统。</li><li>打开 MENU → SET → SD Card → Firmware Update。读完提示，选择备份并核对${f&&!env.Demo?'文件 '+esc(f.Name):'与本机匹配的官方文件'}。</li><li>确认条件无误且电台允许后，按住 YES 约一秒。切勿断电或拔卡，等待自动重启。</li><li>在 SET → Others → Information → Version 核对组件。若设置重置，按官方说明使用 Load Setting。版本一致无法证明内部引导已完全恢复。</li></ol><div class="actions gap-top">${btn('versions','重启后核对版本','chip','small')}${btn('goto-help','官方说明','link','link small')}</div>`)
}
function drawSetup(){
 if(view!=='setup')return;
 if(wizard.lastCard!==chosen){wizard.region='';wizard.lastCard=chosen;setupLock()}
 if(wizard.confirmCard!==chosen)setupLock();
 wizard.lock=sdLocked();
 if(wizard.source==='pack'&&!wizard.ready?.IncludesP2)wizard.source='';
 if(wizard.source==='work'&&!isFusion())wizard.source=wizard.ready?.IncludesP2?'pack':'';
 if(!wizard.source&&isFusion())wizard.source='work';
 const c=selectedCard(),tab=wizard.tab,secure=sdLocked();
 const tabs=[['check','首次检查','checklist'],['fusion','安装 Fusion','layers'],['restore','恢复原厂','back']];
 set('setupTabs',tabs.map(([t,label,i])=>btn('setup-tab',label,i,tab===t?'current':'',false,`data-id="${t}" aria-pressed="${tab===t}"`)).join(''));
 show('setupWarning',secure||env.Demo);
 set('setupWarning',secure?callout('请先停止连接，待电台正常关机后再取卡。 '+btn('disconnect','停止连接','','small'),'warn'):env.Demo?callout('演练只操作临时虚拟卡。模拟文件不能用于电台，退出后清除。','warn'):'');
 const flow=tab==='check'?beforeSetup(c):tab==='fusion'?fusionSetup(c):restoreSetup(c);
 set('setupFlow',flow);
 const box=tab==='fusion'?setupPanel('drive','卡片要求',`<div class="media-pills">${pill('FAT32')+pill('≤ 32 GB')+pill('IC-705 目录')}</div><p>请使用电台格式化的备用 microSDHC 卡。软件不会格式化磁盘。空白介质不能为原厂电台添加启动环境。</p>`+(wizard.ready?.IncludesP2?`<details><summary>随附 ZIP 的 SHA-256</summary>${hashLine(wizard.ready.P2SHA256)}</details>`:'')):setupVault();
 set('setupAside',selectMedia(c)+box);
 show('setupLast',!!lastWrite);
 if(lastWrite)set('setupLast',setupPanel('report','最近一次写卡',`<div class="wrap-between"><div class="grow"><b class="break">${esc(lastWrite.Title)}</b><p>${esc(lastWrite.Message)}</p><span class="hint mono">${esc(lastWrite.Volume)} · ${time(lastWrite.When,true)} · ${lastWrite.Verified} 项</span></div><div class="actions">${btn('save-receipt','导出凭据','download','small')+btn('post-flash','登记开机结果','checklist','small')+btn('goto-sd','备份与撤销','back','small')}</div></div>`,pill(lastWrite.Demo?'演练':'卡上文件已复读','good')));
}
function importFactory(file){
 if(!file||env.Demo)return;
 if(file.size>32*1024*1024){warn('原厂 ZIP / DAT 应小于 32 MiB。请核对文件。');return}
 dialog('保存原厂恢复文件',`<p class="break"><b>${esc(file.name)} · ${size(file.size)}</b></p>`+callout('只在名称、长度和 SHA-256 匹配后保存原始 DAT。请确认来自对应地区 Icom 官网。')+`<p class="hint break">${esc(wizard.ready?.Factory.Home)}</p>`,'核验并保存在本机',()=>saveFactorySource('setup/import',{},file))
}
function saveFactorySource(route,obj,file=null){
 task('核验并保存恢复文件',async()=>{
   const f=await api(route,obj,file);
   wizard.factory=f.Name;wizard.region='';await refreshSetup();toast(f.Demo?'模拟恢复文件已就绪':'已核对并保存 '+f.Name);
 })
}
function setupRecord(){
 const c=selectedCard();
 const data={Format:'STATION-SETUP-1',Build:env.Build,Time:new Date().toISOString(),Demo:env.Demo,Source:'电脑检查和操作员声明，未写入电台',InspectedVersions:wizard.version,OperatorRegion:wizard.region||'未确认',OperatorConfirmedBoot:bootConfirmed(),Card:c?{Key:c.Key,FS:c.FS,Total:c.Total,Free:c.Free,State:c.State,SettingsCount:c.Settings.Count,SettingsArchiveGenerated:wizard.backedUp===settingsKey(c),FusionMedia:c.FusionMedia}:null,FactoryFiles:wizard.ready?.Factory.Items.map(f=>({Name:f.Name,SHA256:f.SHA256,Valid:f.Valid})),InstallBlockedBy:candidateReason(c),RecoveryBlockedBy:factoryReason(c),LastCardOperation:lastWrite?{Action:lastWrite.Action,When:lastWrite.When,Volume:lastWrite.Volume,Verified:lastWrite.Verified,BackupID:lastWrite.BackupID}:null,InternalFlashVerified:false};
 saveJSON(data,(env.Demo?'DEMO-':'')+'IC705-Preflight.json');
}
function setupAction(k,b){
 const c=selectedCard(),id=b.dataset.id;
 if(k==='setup-tab'){wizard.tab=id;drawSetup();window.scrollTo(0,0);return}
 if(k==='setup-refresh'){setupLock();wizard.region='';task('重新核对卡和恢复库',refreshSetup);return}
 if(k==='setup-import'){$('factoryInput').click();return}
 if(k==='setup-sample'){saveFactorySource('setup/save',{Sample:true,Confirm:true});return}
 if(k==='setup-save'){
  dialog('保存当前原厂 DAT',callout('将核对并保存 '+esc(pkg.DataName)+'。只保存原始文件，编辑页的本地说明不参与恢复。'),'确认保存',()=>saveFactorySource('setup/save',{ID:pkg.ID,Confirm:true}));return
 }
 if(k==='setup-audit'&&c){runCardAudit(c);return}
 if(k==='setup-checklist'){setupRecord();return}
 if(k==='setup-settings'&&c){
  task('导出并复核设置副本',async()=>{await api('setup/settings',{VolumeID:c.ID,Stamp:c.Settings.Stamp},null,true);wizard.backedUp=settingsKey(c);drawSetup();toast('设置副本已交给浏览器，请检查下载目录并妥善保管。')});return
 }
 if(k==='setup-plan'&&c){
   if(id==='factory'){if(factoryReason(c)){warn(factoryReason(c));return}planDialog(id,'',{FactoryID:wizard.factory,PackageID:'',Region:wizard.region});return}
   if(id==='stock'){planDialog(id,'',{PackageID:''});return}
   if(candidateReason(c)){warn(candidateReason(c));return}
   const bundle=chosenSource()==='pack'&&id!=='resume';
   planDialog(id,'',{CheckedBoot:bootConfirmed(),Bundled:bundle,PackageID:bundle||id==='resume'?'':pkg?.ID||''});
 }
}
document.addEventListener('change',e=>{
 if(e.target.id==='setupCard'){chosen=e.target.value;setupLock();wizard.region=''}
 else if(e.target.id==='setupBoot'){wizard.compatible=e.target.value==='tested';wizard.confirmCard=chosen}
 else if(e.target.id==='setupFactory'){wizard.factory=e.target.value;wizard.region=''}
 else if(e.target.id==='setupSource'){wizard.source=e.target.value}
 else if(e.target.id==='setupRegion'){wizard.region=e.target.value}
 else return;
 drawSetup();$(e.target.id)?.focus({preventScroll:true});
});
function runCardAudit(c){
 task('只读复核卡上文件',async()=>{
   const r=await api('setup/audit',{VolumeID:c.ID}),total=r.Files.length;
   const state={stock:'普通卡',fusion:'P2.2 启动已启用',off:'SD 启动已停用',held:'上次写入未完成',shackbox:'其他 SD 程序'};
   let body=wrap(`<strong>${esc(r.Volume+'　'+r.Label)}</strong>`,pill(state[r.State]||r.State,r.State==='held'?'warn':''));
   if(total){
     const n=r.Matched+r.Edited;
     body+=callout(`<strong>P2.2　${n} / ${total} 项符合基线</strong><br>原始文件 ${r.Matched}　版本字段变更 ${r.Edited}　缺少 ${r.Missing}　其他差异 ${r.Failed}`,n===total&&r.State!=='held'?'good':'warn');
     const label={match:'相符',metadata:'版本变更',missing:'缺少',changed:'需核对'};
     body+=`<details><summary>程序与资源明细</summary>${table(['文件','结论','SHA-256 前缀'],r.Files.map(x=>[esc(x.Path),pill(label[x.Status]||'需核对',['match','metadata'].includes(x.Status)?'good':'warn'),esc(x.SHA256.slice(0,12)||'—')]))}</details>`;
   }
   for(const f of r.Stock)body+=callout(`<b>${esc(f.Name)}</b>　${esc(f.Valid?(f.Demo?'模拟数据匹配':'已匹配本地参考值'):f.Issue)}${hashLine(f.SHA256)}`,f.Valid?'good':'error');
   if(r.OtherDAT)body+=callout('检测到未收录的 DAT，未读取其内容。请核对文件来源。','warn');
   if(!total&&!r.Stock.length&&!r.OtherDAT)body+=callout('这张普通卡未检测到 SD 启动文件或已知的官方 DAT。');
   body+=`<p class="hint gap-top">${esc(r.Note)}</p>`;
   dialog('只读验卡结果',body,'导出验卡报告',()=>saveJSON(r,(r.Demo?'DEMO-':'')+'IC705-Card-Audit.json'),{wide:true});
 })
}
