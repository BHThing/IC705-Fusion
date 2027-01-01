"""Self-contained interactive demo. Uses production template helpers and apps.js; no server or file handles."""
from pathlib import Path
import base64,sys,json
root=Path(__file__).resolve().parents[1]
web=root/'web'
def read(f):return (web/f).read_text()
skin=read('style.css')+'\n'+read('apps.css')
helpers=read('app.js').split('let session=')[0].replace('/icons.svg#','#')
render=read('apps.js')
catalog=(root/'reference/APPS-P24.json').read_text()
manifest=json.loads((root/'reference/FUSION-SHA256.json').read_text())['files']
fileHash=json.dumps({n:v for n,v in manifest.items() if '/APPS/' in n},separators=(',',':'))
ico='data:image/svg+xml;base64,'+base64.b64encode((web/'station.svg').read_bytes()).decode('ascii')
symbols=read('icons.svg').replace('<svg ','<svg style="position:absolute;width:0;height:0;overflow:hidden" ',1)
doc='''<!doctype html><html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'unsafe-inline';style-src 'unsafe-inline';img-src data:;connect-src 'none';form-action 'none';base-uri 'none'">
<title>Station Desk 1.2.5 · 数字模式补件演练</title><link rel="icon" href="'''+ico+'''"><style>'''+skin+'''
:root{--side:0px}#workspace{max-width:1180px;padding-top:22px}#top{height:auto;min-height:64px;gap:12px;flex-wrap:wrap;padding:12px max(16px,calc((100% - 1120px)/2))}.mock-brand{display:flex;align-items:center;gap:10px}.mock-brand strong{font-size:17px}.mock-brand small{display:block;line-height:1.3}
#previewNav{display:flex;align-items:center;gap:6px;flex-wrap:wrap}
#previewNav button{border-color:transparent;color:var(--sub);padding:7px 12px;min-height:36px;font-size:14px}
#previewNav [aria-pressed=true]{color:#05665e;background:#e6f4f1;border-color:#c3e3da}
#previewNav #appsBadge{border-radius:8px;min-width:18px;text-align:center;padding:2px 6px;background:#d86441;color:white;font-size:12px}
#simHome p{margin:10px 0 16px;max-width:48em}
@media(max-width:710px){#previewNav{width:100%;order:3}#previewNav button{padding-inline:7px;font-size:13px}#previewNav .ico{width:16px;height:16px}}
#scenarios{display:flex;gap:7px;align-items:center;flex-wrap:wrap;padding:0 0 18px;margin-bottom:18px;border-bottom:1px solid var(--stroke)}
#scenarios button{background:#fff;font-size:13px;font-weight:550;min-height:34px;padding:7px 12px}
#scenarios button[aria-pressed=true]{border-color:#12877d;color:#066a62;background:#e1f4ef}
#scenarios span{font-size:13px;color:var(--sub);margin-right:4px}#how{margin-top:16px;padding:16px 19px;border-radius:12px;background:white;border:1px solid var(--stroke);color:var(--sub)}
#how summary{font-weight:600;color:var(--teal);cursor:pointer}#how p{margin-top:9px}
#previewMessage{padding:10px 0;color:var(--teal);font-weight:600;overflow-wrap:anywhere}
#simulation{background:#0b1c2a82;position:fixed;inset:0;z-index:20;display:grid;place-items:center;padding:20px}
#simulation section{background:white;border-radius:18px;padding:23px;width:min(420px,100%);box-shadow:0 15px 40px #19313e22}
#simulation p{margin:8px 0 4px;line-height:1.6}#simulation progress{height:10px}
#previewDetail{border:1px solid var(--stroke);border-radius:16px;width:min(460px,92vw);color:var(--ink)}#previewDetail::backdrop{background:#0d243858}
#previewDetail h2{margin-bottom:10px}#previewDetail p{margin-bottom:16px}#previewDetail pre{max-height:46vh;overflow:auto;white-space:pre-wrap;word-break:break-all}
@media(max-width:540px){#workspace{padding:16px 12px 28px}.mock-brand strong{font-size:15px}#top{align-items:center;padding-inline:12px;min-height:54px}.pagehead p{font-size:13px}#scenarios button{font-size:12px;padding:6px 9px}#scenarios{gap:6px}#scenarios span{width:100%}.pagehead h1{font-size:21px}}
</style></head><body>'''+symbols+'''
<header id="top"><div class="mock-brand"><img width="35" height="35" alt="" src="'''+ico+'''"><div><strong>Station Desk</strong><small>IC-705　/　v1.2.5</small></div></div><div id="previewNav" role="group" aria-label="预览入口">
<button data-page="monitor" aria-pressed="false"><svg class="ico"><use href="#monitor"></use></svg>实机监测</button>
<button data-page="apps" aria-pressed="true"><svg class="ico"><use href="#grid"></use></svg>数字模式补件<span id="appsBadge" hidden></span></button>
</div><span class="tag warn">离线演练 · 不写卡</span></header>
<main id="workspace">
<div id="scenarios" role="group" aria-label="切换演练场景"></div>
<div id="appsBanner" hidden></div>
<section id="simHome" hidden>
<div class="pagehead"><div><h1>实机监测</h1><p>首页提示演练 · 未连接电台</p></div></div>
<article class="panel"><div class="panelhead"><h2><svg class="ico"><use href="#sd"></use></svg>识别 SD 卡</h2></div>
<p>选择上方「未插卡」，再点「缺 2 个应用」模拟插卡。首页会自动显示盘符和缺件。核对盘符后可以直接补齐，也可以进入详情逐项查看。</p>
<button data-act="goto-apps">数字模式补件 <svg class="ico"><use href="#arrow"></use></svg></button></article></section>
<div id="appsHead" class="pagehead"><div><h1>数字模式补件</h1><p>自动检测插入的 SD 卡，核对 Fusion P2.4 的 42 个应用和 6 个系统文件。</p></div>
<button data-act="apps-rescan"><svg class="ico"><use href="#refresh"></use></svg>重新检测</button></div>
<section class="page" id="apps"><div id="appsDemo"></div><div id="appsSummary" role="status" aria-live="polite"></div><div id="appsRecord"></div><div id="appsPanel"></div></section>
<div id="previewMessage" role="status" hidden></div>
<details id="how"><summary>在 Windows 上使用实际软件</summary>
<p>完整解压 Windows 版，保留 EXE 旁边的 Fusion 文件夹。启动 Station Desk，电台正常关机后将 microSD 取出并插入读卡器。实机模式会自动检测。核对盘符后点击「一键补齐」。</p>
<p>建议先备份卡片。按提示等到 48/48 后安全弹出，重新插卡复核。若已有程序校验异常，请先核对完整版本。补件功能不会替换已有程序。本页仅演练操作，不读取或写入任何真实介质。</p></details>
</main><div id="simulation" hidden><section role="status"><h2 id="simTitle"></h2><p id="simText"></p><progress class="app-progress" max="100" value="0" id="simBar"></progress><small>仅演示流程，不访问实际硬件。</small></section></div>
<dialog id="previewDetail"><h2 id="detailHeading"></h2><p id="detailText"></p><pre id="detailData"></pre><button id="detailClose">关闭</button></dialog>
<script>'''+helpers+render+'\nconst catalog='+catalog+';\nconst fileHashes='+fileHash+';\n'+r'''
const env={Demo:true,Workspace:'sample',AppCatalog:catalog},radio={},sdLocked=()=>false;
let view='apps',done=false,working=false,scene='two',seq=0;
const scenarios=[['two','缺 2 个应用'],['empty','缺全部 42 个'],['changed','文件不匹配'],['interrupt','中途拔卡'],['many','多张卡'],['none','未插卡']];
const delay=n=>new Promise(r=>setTimeout(r,n));
function sample(kind,second=false){
 const missing=kind==='empty'?Object.keys(catalog).sort():second?['SSTV.BIN']:['ACARS.BIN','RTTY.BIN'];
 const issues=kind==='changed'?['IC-705/APPS/PSK.BIN']:[];
 return {ID:second?'SIM-4':'SIM-3',Key:second?'SIM-4':'SIM-3',Drive:second?'G:':'F:',Label:second?'备用卡':'P2.4 演练卡',Demo:true,FS:'FAT32',Free:4*2**30,Total:16*2**30,Core:6,
 Checked:new Date().toISOString(),Apps:42-missing.length-issues.length,State:issues.length?'blocked':'missing',Note:issues.length?'PSK.BIN 的校验值不符，已停止补件。':'文件匹配',Missing:missing,Issues:issues,Need:missing.reduce((n,k)=>n+catalog[k].Bytes,0),Ticket:'sample-'+(++seq)}
}
function drawScenarios(){
 $('scenarios').innerHTML='<span>演练场景</span>'+scenarios.map(([k,t])=>'<button aria-pressed="'+(scene===k)+'" data-demo="'+k+'">'+t+'</button>').join('');
}
function makeState(kind){
 scene=kind;appPin='';drawScenarios();appFilter='missing';appChosen='';show('previewMessage',false);
 return {Cards:kind==='none'?[]:kind==='many'?[sample('two'),sample('two',true)]:[sample(kind)],Scanning:false,Last:null,DemoInserted:kind!=='none'}
}
function go(name){
 view=name==='monitor'?'monitor':'apps';
 for(const b of $$('[data-page]'))b.setAttribute('aria-pressed',String(b.dataset.page===view));
 show('appsHead',view==='apps');show('apps',view==='apps');show('simHome',view==='monitor');
 show('previewMessage',false);drawAppWatch();window.scrollTo(0,0)
}
function toast(t){txt('previewMessage',t);show('previewMessage')}
function warn(t){toast(t)}
function detail(head,text,data=''){
 txt('detailHeading',head);txt('detailText',text);txt('detailData',data);$('previewDetail').showModal()
}
function saveJSON(obj){detail('补件记录','演示中仅查看记录。Windows 版可导出 JSON。',JSON.stringify(obj,null,2))}
function step(t,n){txt('simText',t);$('simBar').value=n}
async function task(t,fn){
 if(working)return;
 working=true;txt('simTitle',t);step('正在识别模拟介质…',4);show('simulation');
 try{await fn()}catch(e){warn(e.message)}finally{show('simulation',false);working=false}
}
async function api(action,req={}){
 if(action==='apps/status')return appData;
 if(action==='apps/demo'||action==='apps/rescan'){
   await delay(190);step('正在核对应用与系统文件…',68);await delay(320);
   if(action==='apps/demo')return makeState(req.Kind==='eject'?'none':req.Kind);
   for(const c of appData.Cards)c.Checked=new Date().toISOString();
   return appData
 }
 if(action!=='apps/repair')throw Error('此操作不在演练范围内');
 const c=appData.Cards.find(d=>d.ID===req.VolumeID&&d.Ticket===req.Ticket);
 if(!appReady(c))throw Error('需重新检测卡片');
 const files=c.Missing.slice(),added=[];
 const interrupted=scene==='interrupt'&&files.length===2;
 step('核对随附 P2.4 原包与目标卡…',8);await delay(430);
 for(const f of files){
    step('补齐 '+f+'　'+(added.length+1)+' / '+files.length,12+74*(added.length+1)/files.length);
    await delay(files.length===42?52:430);
    c.Missing.shift();c.Need-=catalog[f].Bytes;c.Apps++;added.push(f);
    if(interrupted)break;
 }
 step(interrupted?'检测到模拟拔卡，正在重新识别…':'正在回读 48 个文件…',92);await delay(440);
 if(!interrupted){c.Ticket='';c.State='complete'}
 c.Checked=new Date().toISOString();
 const message=interrupted?'模拟中断后已重新插卡，ACARS 已补齐。再点一次继续补齐 RTTY。':'已补齐 '+added.length+' 个应用，48/48 文件复核通过';
 appData.Last={CardKey:c.Key,FileSHA256:Object.fromEntries(added.map(n=>['IC-705/APPS/'+n,fileHashes['IC-705/APPS/'+n]])),Build:'1.2.5',Drive:c.Drive,VolumeID:c.ID,Label:c.Label,When:c.Checked,Added:added,Demo:true,Verified:!interrupted,Matched:c.Apps+c.Core,Message:message};
 if(interrupted)toast(message);return appData
}
document.addEventListener('click',async e=>{
 const b=e.target.closest('button');
 if(!b||working||b.disabled)return;
 if(b.id==='detailClose'){$('previewDetail').close();return}
 if(b.dataset.page){go(b.dataset.page);return}
 if(b.dataset.act==='goto-apps'){go('apps');return}
 if(b.dataset.demo){
   const k=b.dataset.demo;
   await task('切换模拟卡',async()=>{await delay(130);step('核对 P2.4 应用清单…',64);await delay(220);appSetData(makeState(k))});return
 }
 if(b.dataset.act==='goto-setup'){detail('先核对固件版本','请在 Windows 软件的「安装与恢复」中确认主程序和已有文件。演练不会替换不匹配的应用。');return}
 if(b.dataset.act)await appAction(b.dataset.act,b)
});
appSetData(makeState('two'));
</script></body></html>'''
dst=Path(sys.argv[1])
dst.write_text(doc,encoding='utf-8')
print(dst,len(doc))

