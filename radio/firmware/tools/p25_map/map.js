"use strict";
const $=s=>document.getElementById(s),txt=(id,v)=>$(id).textContent=v;
const fixture='__FIXTURE__', wasm='__WASM__', script='__WORKER__';
const decode=x=>Uint8Array.from(atob(x),c=>c.charCodeAt(0));
const c=$('canvas'),g=c.getContext('2d',{alpha:false});
const clamp=(v,a,b)=>Math.max(a,Math.min(v,b));
const errors=['','请检查纬度、经度与半径，半径应在 0.1 至 200 km 之间。','无法解析 PBF。请使用未再压缩的 OSM 区域数据。','文件不是有效的 UTF-8 OSM XML。','范围内无可绘制内容。请核对坐标、半径和文件覆盖范围。','输出过大或参数无效。请截取更小的区域。','O7M 格式或校验失败。请重新制作，勿写入电台。','请选用 64 MiB 以内的非空文件。','处理未完成。请缩小数据范围，或使用最新版 Edge / Chrome。','请选择 .osm、.osm.pbf 或 .O7M 文件。'];
const coords=(a,b)=>a.toFixed(5)+'°, '+b.toFixed(5)+'°';
const ext=n=>/\.o7m$/i.test(n)?2:/\.pbf$/i.test(n)?1:/\.(osm|xml)$/i.test(n)?0:-1;
const fmt=b=>b<1048576?(b/1024).toFixed(1)+' KiB':(b/1048576).toFixed(2)+' MiB';
let worker=null,generation=0,request=0,ready=false,demo=false,file=null,busy=false,cache=null,
    start=null,view=null,box=null,pan=null,renderJob=0,timeoutId;
const fields=['lat','lon','radius','type'];
function status(msg,cls=''){txt('status',msg);$('status').className=cls}
function fileName(){return $('name').value.trim().toUpperCase()}
function controls(){
  let valid=/^[A-Z0-9]{1,8}$/.test(fileName())&&!/^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$/.test(fileName());
  txt('dest',valid?'SHACKBOX/MAPS/'+fileName()+'.O7M':'请输入符合要求的文件名');
  $('name').setAttribute('aria-invalid',String(!valid));
  $('save').disabled=!ready||demo||!cache||!valid||busy||ext(file?.name||'')===2;
  for(let id of ['plus','minus','home'])$(id).disabled=!ready;
  $('run').disabled=busy||!file;
  let read=file&&ext(file.name)===2;
  txt('save',read?'仅校验模式':'下载 O7M');
  txt('run',read?'校验并打开':'生成并校验');
  for(let id of fields)$(id).disabled=!!read||busy;
}
function resetResult(){
  ++generation;
  if(worker)worker.terminate();
  worker=null;clearTimeout(timeoutId);cancelAnimationFrame(renderJob);
  busy=ready=false;pan=cache=start=view=box=null;
  for(let key of ['format','length','count'])txt(key,'—');
  for(let key of ['centre','area','notice','scale'])txt(key,'');
  $('demoTag').hidden=true;
  base();
  controls()
}
function bad(code){
 resetResult();status(errors[code]||errors[8],'error');
}
function base(){
  g.setTransform(2,0,0,2,0,0);g.fillStyle='#0c1520';g.fillRect(0,0,480,272);
  g.lineWidth=.55;g.strokeStyle='#1c303e';g.beginPath();
  for(let x=0;x<=480;x+=40){g.moveTo(x,0);g.lineTo(x,272)}
  for(let y=16;y<272;y+=40){g.moveTo(0,y);g.lineTo(480,y)}
  g.stroke()
}
function paint(d){
  base();
  const colors=['#64798b','#e3b577','#ffa142','#3ba2e4','#4fc9da'],thick=[.65,1.3,1.85,1.15,1.45];
  const a=d.lines;
  g.lineCap='round';
  for(let layer of [3,4,0,1,2]){
    g.strokeStyle=colors[layer];g.lineWidth=thick[layer];g.beginPath();
    for(let i=0;i<a.length;i+=5)if(a[i]===layer){g.moveTo(a[i+1],a[i+2]);g.lineTo(a[i+3],a[i+4])}
    g.stroke()
  }
  g.font='11px "Microsoft YaHei",sans-serif';g.textAlign='center';g.fillStyle='#e3f0ef';g.lineWidth=3;g.strokeStyle='#0a1522';
  let labels=new DataView(d.labels.buffer),seen=[],decoder=new TextDecoder();
  for(let pos=0;pos+5<=labels.byteLength&&seen.length<32;){
    let x=labels.getInt16(pos,true),y=labels.getInt16(pos+2,true),n=labels.getUint8(pos+4);
    let name=decoder.decode(d.labels.slice(pos+5,pos+n+5));pos+=n+5;
    let w=g.measureText(name).width/2+4;
    if(x<w||x>480-w||y<18||y>245||seen.some(([a,b,c])=>Math.abs(a-x)<w+c&&Math.abs(b-y)<14))continue;
    g.strokeText(name,x,y);g.fillText(name,x,y);seen.push([x,y,w])
  }
  g.beginPath();g.strokeStyle='#6be7dc';g.lineWidth=1.5;g.arc(240,136,6,0,Math.PI*2);g.stroke();
  g.beginPath();g.moveTo(231,136);g.lineTo(249,136);g.moveTo(240,127);g.lineTo(240,145);g.stroke();
  let meters=10**Math.floor(Math.log10(66*view.mpp)),scale=[5,2,1].find(i=>i*meters<=66*view.mpp)*meters;
  g.strokeStyle='#dae5e7';g.beginPath();g.moveTo(12,239);g.lineTo(12,244);g.lineTo(12+scale/view.mpp,244);g.lineTo(12+scale/view.mpp,239);g.stroke();
  g.textAlign='left';g.fillStyle='white';let val=scale>=1000?scale/1000+' km':scale+' m';g.strokeStyle='#0a1522';g.lineWidth=3;
  g.strokeText(val,12,235);g.fillText(val,12,235);
  txt('scale',view.mpp+' m/px · L'+(d.stats[8]+1));txt('count',String(d.stats[10]));
  txt('centre','视图中心　'+coords(view.lat,view.lon));
  let inside=view.lat>=box[0]&&view.lat<=box[2]&&view.lon>=box[1]&&view.lon<=box[3];
  txt('notice',!inside?'中心已移出文件范围。点右侧定位键可回到初始视图。':d.stats[10]>100000?'仅预览前 100,000 条线段，文件数据完整。':!d.stats[10]&&!d.labels.length?'当前视图暂无道路。请放大或移动地图查看其他层级。':'')
}
function render(){
  if(!worker||!ready||!view)return;
  const id=++request;
  cancelAnimationFrame(renderJob);
  renderJob=requestAnimationFrame(()=>worker?.postMessage({op:'render',id,...view}))
}
function done(d){
 const st=d.stats;cache=d.bytes;busy=false;ready=true;clearTimeout(timeoutId);
 box=[...st.slice(1,5)].map(v=>v/1e6);
 const lat=(box[0]+box[2])/2,lon=(box[1]+box[3])/2;
 start={lat,lon,mpp:demo?30:clamp(Math.round((box[2]-box[0])*111195/270),1,50000)};
 view={...start};
 txt('area','文件范围　'+coords(box[0],box[1])+'  至  '+coords(box[2],box[3]));
 txt('length',fmt(cache.byteLength));txt('format','V'+st[0]+' / '+st[6]+' 层');
 txt('credit',demo?'示例数据 · 无实际地理含义':'© OpenStreetMap contributors');
 $('demoTag').hidden=!demo;
 status(demo?'演示数据 · 校验通过':ext(file.name)===2?'原图可读 · 校验通过':'生成完成 · 校验通过');
 controls();render()
}
async function run(){
 if(!file)return;
 const kind=ext(file.name);
 const lat=$('lat').valueAsNumber,lon=$('lon').valueAsNumber,radius=$('radius').valueAsNumber;
 if(kind!==2&&(!(Math.abs(lat)<=90&&Math.abs(lon)<=180&&radius>=.1&&radius<=200)))return bad(1);
 if(kind<0)return bad(9);
 if(file.size<1||file.size>64*1024*1024)return bad(7);
 resetResult();let version=generation;busy=true;controls();status('读取本地文件','loading');
 try{
   const bytes=await file.arrayBuffer();if(version!==generation)return;
   const url=URL.createObjectURL(new Blob([decode(script)],{type:'text/javascript'}));
   try{worker=new Worker(url)}finally{URL.revokeObjectURL(url)}
   timeoutId=setTimeout(()=>{if(version===generation)bad(8)},180000);
   worker.onerror=e=>{if(version===generation)bad(8)};
   worker.onmessage=e=>{
    if(version!==generation)return;
    const d=e.data;
    if(d.op==='stage')status(kind===2?'核验文件与数据块':'转换并校验地图','loading');
    if(d.op==='error')bad(d.code);
    if(d.op==='done')done(d);
    if(d.op==='view'&&d.id===request)paint(d)
   };
   worker.postMessage({op:'start',wasm,bytes,kind,lat,lon,radius,tiled:$('type').value==='2'},[bytes])
 }catch(e){if(version===generation)bad(8)}
}
function source(f,sample=false) {
  let clearPos=demo;
  file=f;demo=sample;resetResult();
  txt('filename',f?demo?'示例 · 模拟道路':f.name:'选择或拖入文件');
  if(f&&!sample) {
    if(clearPos){$('lat').value='';$('lon').value='';$('radius').value='10'}
    $('name').value=f.name.split('.')[0].replace(/[^a-z0-9]/gi,'').toUpperCase().slice(0,8)||'LOCAL';
  }
  $('src').value='';
  if(f&&ext(f.name)<0){bad(9);return}
  if(f&&ext(f.name)===2){run();return}
  status(f?'填写中心和范围后生成地图':'请选择文件或载入示例');controls()
}
function sample(){
  $('lat').value='40';$('lon').value='116';$('radius').value='20';$('name').value='DEMO';$('type').value='2';
  source(new File([decode(fixture)],'mock.osm'),true);run()
}
function zoom(step){
 if(!view||!ready)return;
 view.mpp=clamp(step>0?Math.floor(view.mpp/2):view.mpp*2,1,50000);render()
}
$('plus').onclick=()=>zoom(1);$('minus').onclick=()=>zoom(-1);
$('home').onclick=()=>{view={...start};render()};
c.onwheel=e=>{if(ready){e.preventDefault();zoom(e.deltaY<0?1:-1)}};
c.onpointerdown=e=>{
 if(!ready||pan||e.button!==0)return;
 c.setPointerCapture(e.pointerId);pan=[e.clientX,e.clientY,e.pointerId]
};
c.onpointermove=e=>{
 if(!pan||!ready||e.pointerId!==pan[2])return;
 const k=480/c.getBoundingClientRect().width*view.mpp/111195;
 view.lat=clamp(view.lat+(e.clientY-pan[1])*k,-90,90);
 view.lon=clamp(view.lon-(e.clientX-pan[0])*k/Math.max(.01,Math.cos(view.lat*Math.PI/180)),-180,180);
 pan=[e.clientX,e.clientY,e.pointerId];render()
};
c.onlostpointercapture=c.onpointerup=c.onpointercancel=()=>{pan=null};
$('sample').onclick=sample;
$('pick').onclick=()=>$('src').click();
$('src').onchange=e=>{if(e.target.files.length)source(e.target.files[0])};
for(let ev of ['dragenter','dragover','dragleave','drop'])document.addEventListener(ev,e=>{
 e.preventDefault();
 $('pick').classList.toggle('over',ev==='dragenter'||ev==='dragover');
 if(ev==='drop'&&e.dataTransfer.files.length)source(e.dataTransfer.files[0])
});
$('run').onclick=run;
$('clear').onclick=()=>{source(null);$('lat').value=$('lon').value='';$('radius').value='10';$('name').value='LOCAL';$('type').value='2';txt('credit','© OpenStreetMap contributors');controls()};
$('name').oninput=controls;
for(let id of fields)$(id).oninput=()=>{if(ready){resetResult();status('范围或格式已修改，请重新生成')}};
$('save').onclick=()=>{
 if(!cache||$('save').disabled||demo)return;
 const url=URL.createObjectURL(new Blob([cache],{type:'application/octet-stream'}));
 const a=document.createElement('a');a.href=url;a.download=fileName()+'.O7M';document.body.appendChild(a);a.click();a.remove();
 setTimeout(()=>URL.revokeObjectURL(url),20000)
};
sample();
