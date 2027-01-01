'use strict';
const $=s=>document.getElementById(s), lcd=$('lcd'), T=(cn,en)=>zh?cn:en;
const esc=s=>String(s).replace(/[&<>"']/g,x=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[x]));
const clamp=(v,l,h)=>Math.max(l,Math.min(v,h)),pad=(v,n=2)=>String(v).padStart(n,'0');
const icons={
 alert:'M6 9a6 6 0 0 1 12 0v5l2 3H4l2-3V9 M10 20q2 2 4 0',
 delivery:'M2 5h20v14H2z M2 6l10 7L22 6 M15 15l2 2 3-3',
 duplex:'M3 8h17l-5-5M21 16H4l5 5',
 alerts:'M3 6h6m4 0h8M3 18h10m4 0h4M11 4a2 2 0 1 1-0.1 0M15 16a2 2 0 1 1-.1 0',
 map:'M3 5l6-3 6 3 6-3v17l-6 3-6-3-6 3z M9 2v17 M15 5v17',
 rx:'M4 20h16 M12 20V10 M7 20l5-10 5 10 M9 6a4 4 0 0 0 0 6 M15 6a4 4 0 0 1 0 6 M5 3a9 9 0 0 0 0 12 M19 3a9 9 0 0 1 0 12',
 gate:'M7 17a5 5 0 0 1-1-10 7 7 0 0 1 13 3 4 4 0 0 1-1 8 M12 21V10 M8 14l4-4 4 4',
 message:'M3 4h18v13H10l-6 4v-4H3z M7 9h10 M7 13h7',
 back:'M11 5l-7 6 7 6 M5 11h10q5 0 5 5t-5 5',
 gear:'M10 2h4l1 3 3 1 3-1 2 5-3 2 1 3 1 2-4 4-3-2-2 1-1 3-4-1-1-3-4-1-2-4 2-3-1-3 3-4 3 1z M16 12a4 4 0 1 1-8 0 4 4 0 0 1 8 0',
 aim:'M12 1v5 M12 18v5 M1 12h5 M18 12h5 M20 12a8 8 0 1 1-16 0 8 8 0 0 1 16 0 M13 12a1 1 0 1 1-2 0 1 1 0 0 1 2 0',
};
function icon(key,w=24){return `<svg width="${w}" height="${w}" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.85" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="${icons[key]}"/></svg>`}
let zh=true,s={},toastTimer,connectionTimer,touch=null,holdTimer,holdBlock=0,angles={multi:0,dial:0};
const ids=['home','menu','quick','gps','setup','rx','stations','map','detail','messages','compose','beacon','legacy','gate','services','ask','wlan','func1','func2','outbox','receipt','msgtools','alerts'];
const hosts=['rotate.aprs2.net','asia.aprs2.net','euro.aprs2.net','noam.aprs2.net'];
const sample=[
 ['JA1SIM','position',-110,49,'/[','Hiking','IS'],
 ['BH2FM-2','object',163,-5,'/;','FIELD DAY','RF','EVENT'],
 ['BG1XYZ-9','position',-85,-49,'/>','Mobile station'],
 ['BH1ABC-3','weather',76,53,'/_','012/008g016t046'],
 ['BI1TST-1','message',null,null,'MSG','HELLO FROM TEST{01','RF','BI1QSO-7'],
 ['BG1ABC-7','igate',69,-58,'/&','IGATE TEST RF'],
 ['BH1NOD-2','position',-164,8,'/r','Portable'],
 ['BG1ABC-7','igate',70,-59,'/&','RX IGATE'],
 ['JA2MAP-5','weather',-160,-32,'/_','Wind 4 m/s','IS']
];
/* MAIL26 */
function blank(){
 clearTimeout(connectionTimer);clearTimeout(holdTimer);clearTimeout(toastTimer);
 s={page:'home',trail:[],lang:zh,mode:'FM',hz:144640000,bound:0,rx:false,manual:false,net:'ok',position:'gps',busy:false,sd:true,
  rf:[],is:[],rfCount:0,isCount:0,seq:0,gated:0,drops:0,posts:0,slot:0,server:0,pass:false,user:'',rfcall:'',radius:50,relay:false,near:false,period:0,interval:10,
  phase:'off',online:false,source:0,sel:0,sort:0,filter:0,raw:false,detail:null,keyboard:null,dest:'',body:'',ask:'',now:0,postAt:-100000,next:0,
  x:0,y:0,mpp:60,follow:true,expanded:false,selected:'',help:false,op:'',last:{},flash:'',baseTime:Date.now(),retryAt:0,altX:0};
 newMail();touch=null;angles.multi=angles.dial=0;updateKnobs();
}
function watch(){return s.rx&&s.bound===s.hz&&s.mode==='FM'}
function verified(){return s.phase==='ok'}
function hasIS(){return ['ok','read'].includes(s.phase)}
function validPos(){return ['gps','fixed'].includes(s.position)}
function loc(){return s.position==='none'?null:s.position==='fixed'?[-20,18]:s.position==='saved'?[-44,-15]:[s.altX,0]}
function coords(x,y){return [(40-y*30/111195).toFixed(6)+'°N',(116+x*30/85180).toFixed(6)+'°E'].join('  ')}
function frequency(hz){return hz?Math.floor(hz/1e6)+'.'+pad(Math.floor(hz/1000)%1000,3)+'.'+pad(Math.floor(hz/10)%100):'---'}
function state(){return ({off:T('未连接','Offline'),wait:T('等待 WLAN','Waiting for Wi-Fi'),tcp:T('连接中','Connecting'),login:T('正在登录','Signing in'),ok:T('已验证','Verified'),read:T('只读','Read only'),denied:T('验证失败','Login failed'),retry:T('等待重连','Reconnecting')})[s.phase]}
function rfstate(){return !s.bound?T('未绑定','Unbound'):!s.rx?T('关闭','Off'):watch()?T('接收中','Receiving'):T('已暂停','Paused')}
function toggle(b){return b?T('开','On'):T('关','Off')}
function tab(key){return ({func1:'FUNCTION · 1',func2:'FUNCTION · 2',home:T('FM 待机','Standby'),quick:T('快捷菜单','Quick menu'),setup:T('APRS 设置','APRS Settings'),rx:T('接收记录','APRS RX List'),stations:T('APRS 台站','Stations'),messages:T('收件箱','Inbox'),msgtools:T('消息工具','Message tools'),outbox:T('发件箱','Outbox'),receipt:T('发件详情','Delivery'),alerts:T('APRS 弹窗','RX Alert'),map:T('APRS 地图','APRS Map'),gate:'iGate / APRS-IS',services:T('网络服务','APRS-IS'),detail:T('报文详情','Packet details'),compose:T('射频短消息','RF message'),beacon:T('射频信标','RF beacon'),legacy:T('APRS 面板','APRS panel'),ask:T('操作确认','Confirm'),gps:'GPS',menu:'MENU',wlan:'WLAN'})[key]||key}
function note(message,ms=2000){
 clearTimeout(toastTimer); $('toast')?.remove();const el=document.createElement('div');el.id='toast';el.className='lcd-toast';el.textContent=message;
 lcd.append(el);toastTimer=setTimeout(()=>el.remove(),ms);
}
function tick(){return (Date.now()-s.baseTime)/1000+s.now}
function dist(p){return p.range||'--'}
function packet(row,add=true){
 const [call,kind,x,y,symbol,comment,source='RF',to='']=row; const here=loc();
 const d=here&&x!=null?Math.round(Math.hypot(x-here[0],y-here[1])*30):null;
 const dir=d!==null?pad((Math.round(Math.atan2(x-here[0],here[1]-y)*180/Math.PI)+360)%360,3)+'°':'';
 const range=d==null?'':(d<1000?d+' m':(d/1000).toFixed(1)+' km')+'  '+dir;
 let pos='>'+comment;
 if(x!=null){
   const fmt=(num,len)=>pad(Math.floor(num),len)+String(((num%1)*60).toFixed(2)).padStart(5,'0');
   pos='!'+fmt(40-y*30/111195,2)+'N'+symbol[0]+fmt(116+x*30/85180,3)+'E'+symbol[1]+comment;
   if(kind==='object')pos=';'+to.padEnd(9)+'*031205z'+pos.slice(1);
 }else if(kind==='message')pos=':'+to.padEnd(9)+':'+comment;
 const stamp=new Date(Date.UTC(2026,11,28,3,12,5)+(s.seq*5+tick())*1000).toISOString();
 const record={call,kind,x,y,symbol,comment,source,to,seq:++s.seq,d,range,when:stamp.slice(11,19),date:stamp.slice(0,10),hz:s.hz,raw:call+'>APRS,'+(source==='RF'?'WIDE1-1':'qAC,TEST')+':'+pos};
 let list=source==='RF'?s.rf:s.is;list.unshift(record);if(list.length>(source==='RF'?64:32))list.pop();
 if(source==='RF'){
  s.rfCount++;
  if(add&&s.relay&&verified()&&watch()){
    if(s.last[record.raw]!==undefined&&tick()-s.last[record.raw]<30)s.drops++;
    else{s.last[record.raw]=tick();s.gated++}
  }
 }else s.isCount++;
 ingest(record,add);return record;
}
function preset(mode){
 blank();s.op=mode;
 if(mode==='none'){draw();return}
 s.rx=true;s.bound=s.hz;s.user='BI1QSO-7';s.rfcall='BI1QSO-7';
 if(mode==='alert'){
   packet(sample[2],false);s.lastLetter=['W8TEST-9','message',null,null,'MSG','MEET ON THE HILL AT 1200 UTC{X4','RF',s.rfcall];s.serial=4;
   packet(s.lastLetter);service(tick())
 }else if(mode==='duplex'){
   s.online=true;s.phase='ok';s.pass='ok';s.manual=true;s.relay=1;s.page='gate';
   packet(['W8TEST-9','position',-85,-49,'/>','Mobile station'],false);s.gateMode=2;ask('relay');return
 }else if(mode==='delivery'){
   s.manual=true;s.dest='W8TEST-9';s.body='TEST 01';s.page='messages';outgoing();return
 }else if(mode==='alerts'){s.page='alerts'}
 else if(mode==='gate'){s.page='gate'}
 else{
  [0,1,2,3,4,5].forEach(i=>packet(sample[i],false));s.page=mode==='message'?'messages':mode;if(mode==='message')s.source=3;s.mpp=30;
 }
 draw();
}
function show(to,clear=false){
 if(!ids.includes(to))return;
 if(s.pop&&to!=='home')dismiss();
 if(to==='messages'&&s.letters.length)s.source=3;
 if((to==='rx'||to==='stations')&&s.source===3)s.source=0;
 if(clear)s.trail=[];
 if(to===s.page&&!clear)return;
 const existing=s.trail.findLastIndex?s.trail.findLastIndex(x=>x[0]===to):s.trail.map(x=>x[0]).lastIndexOf(to);
 if(existing>=0){s.sel=s.trail[existing][1];s.trail.length=existing}
 else {if(!clear&&s.page!==to)s.trail.push([s.page,s.sel]);s.sel=0}
 s.page=to;s.keyboard=null;s.raw=false;s.expanded=s.help=false;
 if(to==='beacon'){s.dest='';s.body=''}
 if(to==='map'&&s.follow&&loc())[s.x,s.y]=loc();
 draw()
}
function back(){
 if(s.pop){dismiss();draw();return}
 if(s.keyboard){s.keyboard=null;draw();return}
 if(s.page==='map'&&(s.help||s.expanded)){s.help?s.help=false:s.expanded=false;draw();return}
 if(s.page==='quick'){show('home',true);return}
 [s.page,s.sel]=s.trail.pop()||['home',0];s.raw=false;s.expanded=s.help=false;draw()
}
const style=(x,y,w,h,px)=>`left:${x}px;top:${y}px;width:${w}px;height:${h}px;${px?'font-size:'+px+'px;':''}`;
const box=(x,y,w,h,body='',cls='',px=0,extra='')=>`<div class="at ${cls}" style="${style(x,y,w,h,px)}${extra}">${body}</div>`;
const title=(x,y,w,h,value,px=16,cls='')=>box(x,y,w,h,`<span class="label">${esc(value)}</span>`,'leftward '+cls,px);
const btn=(x,y,w,h,op,text,cls='',px=16,label='')=>`<button class="at ${cls}" data-op="${op}" ${label?'aria-label="'+esc(label)+'"':''} style="${style(x,y,w,h,px)}">${text}</button>`;
const bar=(...k)=>[...k,['exit',T('返回','Back')]].map(([op,n],i)=>btn(5+i*119,225,i===3?113:114,42,op,n,i===3?'ac':'')).join('');
const tile=(i,id,t,val,on=false)=>btn(5+i%2*238,39+Math.floor(i/2)*59,232,55,id,`<small class="${on?'cyan':'lite'}">${esc(t)}</small><b>${esc(val)}</b>`,'tile'+(on?' ac':''));
const topBand=()=>box(0,0,480,37,'','top');
function head(){
 return topBand()+(s.page==='setup'?title(10,4,82,28,T('设置','Setup'),18,'section')+btn(92,2,96,34,'go:alerts',T('弹窗','RX Alert')):title(11,3,179,28,tab(s.page),18,'section'))+btn(193,2,90,34,'go:rx',T('记录','RX List'))+
  (s.page==='setup'?btn(288,2,91,34,'go:gate','iGate'):btn(288,2,91,34,'go:setup',T('设置','Setup')))+btn(384,2,91,34,'go:map',T('地图','Map'),'ac')
}
function home(){
 let activity=verified()&&watch()&&s.relay?(s.relay===2?'2W':'IG'):hasIS()?'IS':s.rx?'AP':'';
 let pic=`<img draggable="false" alt="" class="homebase" src="${ASSETS.home[zh?'zh':'en']}">`;
 if(s.hz!==144640000)pic+=box(74,58,309,50,frequency(s.hz),'',44,'background:#0b0f14;font-weight:600;letter-spacing:-.7px');
 if(activity)pic+=box(167,0,28,21,activity,watch()?'green':'lite',12);
 return pic+badge()+(s.pop?popup():'');
}
function quickList(){return [
 ['rx',T('APRS 接收记录','APRS RX List')],['stations',T('APRS 台站','APRS Stations')],['map',T('APRS 地图','APRS Map')],['gate','iGate / APRS-IS'],
 ['messages',T('APRS 短消息','APRS Messages')],['beacon',T('APRS 信标','APRS Beacon')],['setup',T('APRS 设置','APRS Settings')],['old',T('接收回放','Instant Replay')],
 ['old',T('保存回放','Save Replay')],['old',T('仪表切换','Meter Select')],['gps',T('GPS 信息','GPS Information')]]}
function quick(){
 let list=quickList(),k=Math.floor(s.sel/4);
 return home()+box(52,24,428,248,'','',0,'background:#03080a')+box(52,24,428,21,tab('quick'),'top',16)+box(431,24,48,21,(k+1)+'/3','',13)+
 list.slice(k*4,k*4+4).map(([v,n],i)=>btn(53,45+56*i,362,56,'quickitem:'+v,n,'listkey'+(s.sel===i+k*4?' sel':''),18)).join('')+
 box(411,45+k*76,4,74,'','',0,'background:#adbed580')+btn(422,50,54,79,'prev','▲','arrow',22)+btn(422,140,54,82,'next','▼','arrow',22)+btn(422,231,54,36,'exit',icon('back'),'arrow',18,T('返回','Back'))
}
function hereName(){return ({gps:'GPS',fixed:T('固定坐标','Fixed'),none:T('未定位','No fix'),saved:T('保存点 · 仅查看','Saved · view only')})[s.position]}
function setup(){return head()+
 tile(0,'bind',T('绑定当前 FM 并接收','Bind current FM + RX'),frequency(s.hz)+' FM')+
 tile(1,'rxen',T('后台接收','Background RX'),rfstate()+'  '+frequency(s.bound),watch())+
 tile(2,'manual',T('QUICK 射频权限','QUICK radio access'),s.manual?T('接收和发射','RX + TX'):T('仅接收','RX only'),s.manual)+
 tile(3,'go:gps',T('本机位置','My position'),hereName(),!!loc())+
 tile(4,'go:legacy',T('原 APRS 面板','APRS panel'),T('雷达 / 定时信标','Radar / Timer'))+
 tile(5,'go:gate','iGate / APRS-IS',state(),hasIS())+
 bar(['go:stations',T('台站','Stations')],['go:messages',T('短消息','Messages')],['go:beacon',T('信标','Beacon')])
}

function rows(){
 let a=(s.source===0?s.rf:s.source===1?s.is:[...s.rf,...s.is].sort((a,b)=>b.seq-a.seq)).slice();
 if(s.page==='messages')a=s.source===3?s.letters.slice():a.filter(p=>p.kind==='message'&&!p.duplicate&&!p.control);
 if(s.page==='stations'){
  a=a.filter((p,i)=>a.findIndex(v=>v.call===p.call)===i);
  if(s.filter)a=a.filter(p=>[true,p.d!=null,p.kind==='weather',p.kind==='object'][s.filter]);
  if(s.sort===1)a.sort((p,q)=>p.call.localeCompare(q.call));
  if(s.sort===2)a.sort((p,q)=>(p.d??1e12)-(q.d??1e12));
 }
 return a;
}
function typeName(p){return ({position:T('位置','Pos'),object:T('物件','Obj'),message:T('消息','Msg'),weather:T('气象','WX'),igate:'iGate'})[p.kind]}
function list(){
 const a=rows();s.sel=clamp(s.sel,0,Math.max(a.length-1,0));const k=Math.floor(s.sel/4);
 const msg=s.page==='messages';
 let t=topBand()+title(10,3,msg?99:136,28,tab(s.page),18,'section')+btn(150,2,94,34,'source',['RF','APRS-IS','RF + IS',T('本台','Mine')][s.source],'ac');
 if(msg&&inboxCount())t+=box(111,5,28,26,inboxCount(),'unread',16,'border-radius:11px');
 if(s.page==='stations')t+=btn(249,2,109,34,'sort',T(['最近收到','按呼号','按距离'],['Last heard','Callsign','Distance'])[s.sort])+btn(363,2,112,34,'filter',T(['全部','有距离','气象','物件'],['All','In range','Weather','Objects'])[s.filter]);
 else t+=(s.page==='rx'?btn(249,2,109,34,'go:stations',T('台站','Stations')):btn(249,2,109,34,'new',T('新建','New')))+(msg?btn(363,2,112,34,'go:outbox',T('发件箱','Outbox'),'ac'):btn(363,2,112,34,'go:gate','iGate'));
 if(!a.length)t+=title(18,73,453,30,T('暂无符合条件的 APRS 报文','No matching APRS packets yet'),18)+title(18,108,447,32,'RF   '+rfstate()+'      APRS-IS   '+state(),16,'cyan')+btn(16,157,200,43,'go:setup',tab('setup'),'ac')+btn(222,157,186,43,'go:gate','iGate / APRS-IS');
 a.slice(4*k,4*k+4).forEach((p,i)=>{
 const b=box(6,5,40,34,esc(p.symbol),'tag',16)+(p.unread?box(37,2,10,10,'','',0,'background:#ffc258;border-radius:7px'):'')+title(54,0,145,22,p.call,18,p.unread?'warm section':'section')+title(54,21,145,21,p.kind==='message'?p.to:dist(p),14,'lite')+
 title(202,0,153,22,p.source+'   '+typeName(p),14,p.source==='RF'?'green':'cyan')+title(202,21,153,21,p.comment,14,'lite')+
 title(365,0,100,22,p.when,16)+title(365,21,100,21,p.date,14,'lite');
 t+=btn(5,39+46*i,470,44,'row:'+(4*k+i),b,'row'+(s.sel===4*k+i?' ac':'')+(p.source==='IS'?' net':''));
 });
 return t+btn(5,225,65,42,'prev','▲')+box(76,225,118,42,(k+1)+' / '+Math.max(1,Math.ceil(a.length/4))+'   UTC','',16)+btn(199,225,63,42,'next','▼')+btn(267,225,105,42,msg?'go:msgtools':'go:setup',msg?T('消息工具','Tools'):T('设置','Setup'))+btn(377,225,98,42,'exit',T('返回','Back'),'ac')
}
function detail(){
 const p=s.detail,net=p.source==='IS';
 let v=topBand()+title(12,1,178,34,p.call,22,'section')+title(205,2,265,30,p.date+'  '+p.when+' UTC',16,'lite')+title(12,40,456,24,(net?'APRS-IS':'RF   '+frequency(p.hz))+'    '+typeName(p)+'  '+p.symbol,16,net?'cyan':'green');
 if(!s.raw)v+=title(12,70,451,25,p.x!=null?coords(p.x,p.y):'→  '+p.to,18)+title(12,100,457,24,p.x!=null?T('距离 / 方位','Range / Bearing')+'  '+dist(p)+'  '+p.to:'',16,'cyan');
 v+=box(12,s.raw?73:137,454,s.raw?142:77,esc(s.raw?p.raw:p.comment),'radio-card',s.raw?14:16);
 return v+bar(['raw',s.raw?T('详情','Details'):T('原始报文','Raw')],p.mine?['unread',T('标为未读','Unread')]:['locate',T('地图','Map')],[net?'go:gate':p.control?'go:outbox':'reply',net?'iGate':p.control?T('发件箱','Outbox'):T('回复','Reply')])
}
function gate(){
 const link=s.page==='gate';
 const topRow=topBand()+title(10,4,162,28,tab(s.page),18,'section')+btn(172,2,103,34,'go:setup',T('APRS 设置','Setup'))+btn(280,2,95,34,'go:map',T('地图','Map'))+
 btn(380,2,95,34,link?'go:services':'go:gate',link?T('服务','Services'):T('连接','Link'),'ac');
 if(link)return topRow+
 tile(0,'edit:user',T('网络呼号 / SSID','APRS-IS call / SSID'),s.user||T('点按输入','Enter call'))+
 tile(1,'edit:pass',T('验证码 · 仅本次','Passcode · RAM only'),s.pass?T('已设置','Set'):T('空白为只读','Blank = read only'))+
 tile(2,'server',T('服务器 · TCP 14580','Server · TCP 14580'),hosts[s.server])+
 tile(3,'connect',s.online?T('点按断开','Tap to disconnect'):T('点按连接','Tap to connect'),state(),s.online)+
 tile(4,'relay',T('iGate 转发模式','iGate mode'),!s.relay?toggle(false):!watch()?T('频点暂停','Off channel'):s.relay===2?T('双向  RF ↔ IS','Two-way  RF ↔ IS'):T('单向  RF → IS','One-way  RF → IS'),s.relay)+
 tile(5,'near',T('订阅附近台站','Nearby stations'),toggle(s.near)+'  '+s.radius+' km',s.near)+
 bar(['go:wlan','WLAN'],['retry',T('重连','Retry')],['go:services',T('网络服务','Services')]);
 return topRow+title(10,39,460,24,state()+'   RF '+s.rfCount+'   IS '+s.isCount+'   '+T('上行','Up')+' '+s.gated+'   '+T('下行','Down')+' '+s.down,16,'cyan')+
 title(10,65,461,24,T('过滤','Filtered')+' '+s.drops+' / '+s.filtered+'   '+T('丢弃','Lost')+' '+s.loss+'   '+T('发布','Posts')+' '+s.posts+'   ACK '+s.ackCount,14,'lite')+
 tile(2,'edit:radius',T('订阅半径 · 1 至 500 km','Radius · 1 to 500 km'),s.radius+' km',s.near)+
 tile(3,'post',T('网络位置 · 公开','Public IS position'),T('发布一次','Post once'))+
 tile(4,'auto',T('定时发布本机位置','Periodic IS position'),s.period?s.period+' min':toggle(0),!!s.period)+
 tile(5,'forget',T('断开网络','Disconnect'),T('清除验证码','Clear passcode'))+
 bar(['go:rx',T('记录','RX List')],['go:stations',T('台站','Stations')],['go:gate',T('连接','Link')]);
}
function compose(){
 let b=s.page==='beacon';
 return head()+btn(9,39,223,34,'edit:rfcall',T('射频呼号','RF call')+'  '+(s.rfcall||T('设置','Set')),'ac')+
 title(244,43,227,25,frequency(s.bound)+' FM  '+rfstate(),16,'cyan')+(b?
 title(10,84,457,26,validPos()?coords(...loc()):T('需要 GPS 或固定坐标','GPS or selected fixed site needed'),18)+btn(9,129,225,47,'go:gps',T('本机位置','My position'))+btn(240,129,231,47,'go:legacy',T('雷达 / 定时信标','Radar / Timer')):
 title(10,83,100,35,T('收件人','To'),16,'lite')+btn(113,76,357,47,'edit:dest',s.dest||T('呼号及 SSID','Call and SSID'))+
 title(10,140,100,33,s.body.length+' / 67',16,'lite')+btn(113,132,357,47,'edit:body',s.body?esc(s.body.length>24?s.body.slice(0,21)+'...':s.body):T('输入正文','Message text')))+
 title(10,184,460,26,!s.manual?T('仅接收。可到设置开启收发','RX only. Enable RX + TX in Setup'):b?T('仅发送一次信标','One beacon only'):s.retry?T('等待 ACK，每 30 秒重发，共最多 5 次','ACK wait 30 s, up to 5 attempts'):T('仅发送一次，等待 ACK','One attempt, then wait for ACK'),14,'warm')+
 bar(['go:setup',T('设置','Setup')],['go:messages',T('消息','Messages')],['send',T('发送','Send')])
}
function askUI(){
 const a={
 connect:[T('连接 APRS-IS','Connect to APRS-IS'),s.user+'  ·  '+hosts[s.server],T('明文 TCP。只在可信网络使用','Plain TCP. Use a trusted network')],
 near:[T('订阅附近台站','Nearby stations'),T('服务器将收到本机位置和半径','The server receives your location and radius'),T('仅用于订阅。无定位时暂停','Subscription only. Pauses without a fix')],
 relay:[T('iGate 转发模式','iGate mode'),[T('停止射频与网络间的转发','Stop relaying in both directions'),T('只把收到的合规 RF 报文转到公开网络','Forward eligible RF packets to APRS-IS'),T('网络定向消息将经电台自动发射','Internet messages will transmit on RF')][s.gateMode],s.gateMode===2?T('仅限 30 分钟内直接听到的台站','Only stations heard directly in 30 min'):T('不从网络自动发射','No Internet traffic on RF')],
 manual:[T('允许 QUICK 收发','Allow QUICK RX and TX'),T('仅本次开机。回执和双向网关另行开启','Session only. ACK and two-way need consent'),T('全局发射开关和保护继续生效','Master TX and all interlocks still apply')],
 ackMode:[T('自动回复 ACK','Automatic ACK'),T('对本台收到的带号短消息自动发回执','Auto TX a receipt for numbered RF messages'),T('只在绑定频率有效。请确认允许发射','Bound FM only. Check TX permission')],
 withdraw:[T('取消待发消息','Cancel message'),T('取消后不再重发，保留发件记录','Stop retries and keep the outbox entry'),T('已发出的报文无法撤回','Sent packets cannot be recalled')],
 clearSent:[T('清除已结束的消息','Clear finished messages'),T('保留正在等待发送或回执的消息','Active entries will be kept'),T('清除后无法恢复','Cleared records cannot be restored')],
 send:[s.dest?T('发送射频短消息','Send RF message'):T('确认单次射频发射','Confirm one RF transmission'),s.rfcall+'   '+frequency(s.hz)+' FM   →   '+(s.dest||'APRS'),s.dest?s.body:T('公开发送当前位置','Transmit current position publicly')],
 post:[T('公开发布本机位置','Publish my location'),T('通过 APRS-IS 发布一次','Send once to public APRS-IS'),T('仅通过网络。位置可被他人长期保存','Internet only. Others may retain this position')],
 auto:[T('公开发布本机位置','Publish my location'),s.interval?T('每 '+s.interval+' 分钟发布一次，持续到断开','Every '+s.interval+' min until disconnected'):T('关闭定时发布','Stop periodic position posts'),T('仅通过网络。位置可被他人长期保存','Internet only. Others may retain this position')]
 }[s.ask];
 return title(16,7,449,35,a[0],22,'cyan section')+box(13,51,454,2,'','',0,'background:#30455c')+title(16,69,451,34,a[1])+(s.ask==='send'&&s.dest?box(16,106,448,88,esc(a[2]),'wrap26 warm',16):title(16,110,451,34,a[2],16,'warm'))+
 (s.ask==='relay'?[0,1,2].map(i=>btn(12+i*155,146,148,42,'gateMode:'+i,[T('关闭','Off'),T('单向','One-way'),T('双向','Two-way')][i],s.gateMode===i?'ac':'')).join(''):'')+
 (s.ask==='auto'?[0,10,30,60].map((k,i)=>btn(12+i*116,149,109,40,'minutes:'+k,k?k+' min':T('关闭','Off'),k===s.interval?'ac':'')).join(''):'')+
 btn(12,199,223,56,'exit',T('取消','Cancel'))+btn(243,199,225,56,'accept',T('确认','Confirm'),'ac')
}
function keyboard(){
 if(s.keyboard.id==='body')return box(0,0,480,272,messagePad(s.keyboard),'',0,'background:#080f19');
 let q=s.keyboard,sec=q.id==='pass',num=sec||q.id==='radius',s1=sec?'*'.repeat(q.v.length):q.v;
 let v=title(12,4,163,26,({user:'APRS-IS CALL',pass:'APRS-IS PASS',rfcall:'APRS RF CALL',dest:'APRS TO',body:'APRS TEXT',radius:'1 - 500 km'})[q.id],16,'cyan')+
 box(171,5,289,23,esc(s1)+'_','inp',16);
 const k=(x,y,w,h,op,t)=>btn(x,y,w,h,op,t,'key'+(op==='ent'?' ent':''),16);
 if(num){
  [...'123456789<0'].forEach((ch,i)=>v+=k(15+i%3*84,37+Math.floor(i/3)*48,78,42,ch==='<'?'del':'input:'+ch,ch==='<'?T('删除','DEL'):ch));
  v+=k(267,37,89,138,'ent',T('确认','ENT'))+k(267,181,89,42,'exit',icon('back'));
  if(sec)v+=box(359,39,102,149,T('模拟专用\n12345\n请勿输入\n真实验证码','Demo only\n12345\nNo real\npasscode'),'radio-card warm',14,'padding:14px 6px;text-align:center');
 }else{
  [...'1234567890QWERTYUIOPASDFGHJKL/ZXCVBNM-'].forEach((ch,i)=>v+=k(13+i%10*45,37+Math.floor(i/10)*40,40,34,'input:'+ch,ch));
  v+=k(373,157,85,34,'del',T('删除','DEL'))+k(13,197,265,34,'space',T('空格','SPACE'))+k(283,197,85,34,'ent',T('确认','ENT'))+k(373,197,85,34,'exit',icon('back'));
 }
 return box(6,26,468,244,v,'kb')
}
function mapStations(){
 const a=[...s.rf,...s.is].sort((a,b)=>b.seq-a.seq).filter(p=>p.x!=null);
 return a.filter((v,i)=>a.findIndex(p=>p.call===v.call)===i).map(p=>({...p,px:240+(p.x-s.x)*30/s.mpp,py:136+(p.y-s.y)*30/s.mpp})).filter(p=>p.px>=0&&p.px<480&&p.py>=0&&p.py<272)
}
function mapView(){
 const pos=loc(),scale=30/s.mpp,xy=(x,y)=>[240+(x-s.x)*scale,136+(y-s.y)*scale],visible=mapStations();
 let str='<defs><pattern id="grid" width="40" height="40" patternUnits="userSpaceOnUse"><path d="M40 0H0V40" stroke="#223145" stroke-width="1.5" fill="none"/></pattern></defs><rect width="480" height="272" fill="#101620"/>';
 const loaded=s.sd&&Math.max(Math.abs(s.x),Math.abs(s.y))<623;
 if(loaded){
   const palette={residential:['#565d69',.8],secondary:['#7b8490',1],river:['#4184bf',1.45],primary:['#dab874',1.3],motorway:['#ee943e',2.2],trunk:['#efa450',2.3]};
   for(const [kind,...pts] of ASSETS.roads){
    const c=palette[kind];
    str+=`<polyline points="${pts.map(p=>xy(...p).map(v=>v.toFixed(1)).join(',')).join(' ')}" fill="none" stroke="${c[0]}" stroke-width="${c[1]}" stroke-linejoin="round"/>`
   }
 }else str+='<rect width="480" height="272" fill="url(#grid)"/>';
 if(pos){const [x,y]=xy(...pos);str+=`<g transform="translate(${x} ${y})"><circle r="9" fill="#071d35"/><circle r="7" fill="#067fe6" stroke="white" stroke-width="1.5"/><path d="M-4 0H4M0-4V4" stroke="white"/></g>`}
 const labels=[];
 for(const a of visible.slice().sort((a,b)=>(b.call===s.selected)-(a.call===s.selected))){
    const x=a.px,y=a.py,col=a.kind==='igate'?'#ffbf57':a.source==='IS'?'#92bcff':'#54eab0';
    const chosen=a.call===s.selected,word=a.kind==='object'?a.to:a.call,w=word.length*9+15;
    let left=x+8;if(left+w>(s.expanded?335:423))left=x-w-8;
    const valid=!s.help&&y>51&&y<195&&left>1&&left+w<(s.expanded?335:423)&&!labels.some(q=>Math.abs(q.y-y)<21&&q.x<left+w&&q.x+q.w>left);
    if(valid)labels.push({x:left,y,w});
    str+=`<g data-op="pick:${a.call}" style="cursor:pointer"><circle cx="${x}" cy="${y}" r="11" fill="transparent"/><circle cx="${x}" cy="${y}" r="5" fill="${col}" stroke="#0a1a2a" stroke-width="2"/>${chosen?`<circle cx="${x}" cy="${y}" r="9" fill="none" stroke="#fff" stroke-width="2"/>`:''}${valid?`<rect x="${left}" y="${y-10}" width="${w}" height="20" rx="4" fill="#081725"/><text x="${left+w/2}" y="${y+5.25}" font-size="14" text-anchor="middle" fill="${chosen?'white':col}">${esc(word)}</text>`:''}</g>`;
 }
 const bar=[1,2,5,10,20,50,100,200,500,1000,2000,5000,10000,20000,50000,100000,200000,500000,1000000].filter(x=>x<=s.mpp*90).pop()||1;
 str+=`<path d="M8 215v4h${bar/s.mpp}v-4" stroke="white" fill="none" stroke-width="1.3"/>`;
 let r=`<svg id="map" viewBox="0 0 480 272" xmlns="http://www.w3.org/2000/svg">${str}</svg>`;
 r+=box(6,6,34,49,'N<br><span style="font-size:20px;color:#ff9f94">▲</span>','glass',14,'flex-direction:column')+
 box(46,6,102,32,s.follow?(s.position==='gps'?'GPS':hereName().split(' · ')[0]):T('自由移动','Panning'),'glass green',14)+
 btn(153,6,152,32,'help',loaded?'DEMO.O7M':s.sd?T('超出地图范围','Out of area'):T('无底图 · 网格','Grid · No map'),'glass lite',14)+
 btn(310,6,78,32,'go:stations',T('台站','Stations'),'glass',14)+btn(393,6,81,32,'go:gate','iGate','ac',16);
 const mk=(x,y,op,label)=>btn(x,y,42,40,op,label,'mapkey'+(op==='centre'?' central':''),22,op);
 if(s.expanded){
  r+=mk(338,70,'out','−')+mk(384,70,'north','▲')+mk(430,70,'in','+')+mk(338,116,'west','◀')+mk(384,116,'centre',icon('aim',28))+mk(430,116,'east','▶')+mk(384,162,'south','▼');
 }else r+=mk(430,70,'in','+')+mk(430,116,'out','−')+mk(430,162,'centre',icon('aim',28));
 let focus=visible.find(p=>p.call===s.selected),d=pos?Math.hypot(s.x-pos[0],s.y-pos[1])*30:0;
 let desc=focus?focus.call+'  '+dist(focus):!pos?T('点按查看操作','Tap for controls'):s.follow?T('跟随  ·  ','Follow  ·  ')+s.mpp+' m/px':T('中心 ','Centre ')+(d/1000).toFixed(1)+' km';
 if(!s.help)r+=box(5,191,91,19,bar>=1000?bar/1000+' km':bar+' m','glass',14);
 if(loaded)r+=box(108,205,306,18,T('模拟底图 · 非实际地理数据','Synthetic map · sample data only'),'glass lite',13);
 r+=btn(5,228,147,38,'go:setup',frequency(s.hz)+'  FM','glass')+btn(157,228,43,38,'go:setup',icon('gear'),'glass cyan',16,T('设置','Setup'))+
 btn(205,228,210,38,'help',esc(desc),'glass cyan',14)+btn(420,224,54,43,'exit',icon('back',28),'glass',16,T('返回','Back'));
 if(s.help)r+=btn(41,59,372,136,'help',box(2,11,368,23,(loaded?'DEMO.O7M':'---')+'  '+s.mpp+' m/px   ·   '+hereName(),'',15)+box(0,39,370,19,'SHACKBOX/MAPS/*.O7M','green',14)+box(0,67,370,20,T('拖动平移 · 主旋钮缩放 · MULTI 选台','Drag to pan · MAIN zoom · MULTI select'),'lite',14)+box(0,96,370,20,T('长按定位键展开方向键','Hold the centre key for arrows'),'cyan',14),'glass');
 return r
}
function simple(){
 if(s.page==='func1'||s.page==='func2'){
  const second=s.page==='func2';
  const base=`<img class="homebase" alt="FUNCTION" src="${ASSETS[s.page][zh?'zh':'en']}">`;
  const h=(x,y,w,op,label)=>btn(x,y,w,46,op,'','hitzone',14,label);
  return base+h(165,213,74,'funcpage:1','1')+h(242,213,74,'funcpage:2','2')+h(380,213,88,'home',T('返回','Back'))+
   box(301,32,161,22,'2M  '+(s.hz/1e6).toFixed(6).replace(/(\d{3})$/,'.$1'),'lite',14,'background:#080e1a')+
   (second?btn(288,135,88,68,'quickitem:setup','APRS<br>'+(!s.rx?'OFF':!watch()?T('暂停','Paused'):s.manual?'RX + TX':'RX'),watch()?'ac':'',15)+
   btn(380,135,88,68,'quickitem:gate','iGate<br>'+(!s.online?'OFF':s.phase==='read'?'IS RX':!verified()?'...':s.relay&&watch()?'RF &gt; IS':'APRS-IS'),hasIS()?'ac':'',15)+
   box(13,137,269,29,'OFF 0.6000  TX '+(s.hz/1e6).toFixed(6).replace(/(\d{3})$/,'.$1'),'cyan',16,'background:#091521'):'')
 }
 if(s.page==='gps')return `<img alt="GPS" class="homebase" src="${ASSETS.gps[zh?'zh':'en']}">`+btn(302,24,85,21,'go:setup','APRS','ac')+btn(320,232,72,35,'poscycle',T('位置','Position'))+btn(401,231,74,36,'exit',icon('back'),'arrow')+box(236,44,243,92,hereName()+'<br>'+(loc()?coords(...loc()).replace('  ','<br>'):'--'),'top',16,'text-align:center;line-height:1.55');
 if(s.page==='menu')return topBand()+title(12,2,240,32,'MENU    /    Fusion',18,'section')+box(11,51,458,41,T('本次预览入口','Preview shortcuts'),'gray')+[['gps','GPS'],['legacy','APRS'],['map',tab('map')]].map(([a,b],i)=>btn(11+i*155,102,146,69,'go:'+a,b,'ac')).join('')+btn(350,224,118,42,'exit',T('返回','Back'));
 if(s.page==='wlan')return topBand()+title(12,3,200,30,'WLAN',18)+title(12,53,456,26,T('仅演示连接状态，不接入网络','Simulated link only. No real network.'))+
 btn(12,97,220,60,'wifi:ok',T('连接成功','Connected'),s.net==='ok'?'ac':'')+btn(244,97,220,60,'wifi:down',T('断开 WLAN','Offline'),s.net==='down'?'ac':'')+btn(350,224,118,42,'exit',T('返回','Back'));
 return `<img class="homebase" alt="APRS" src="${ASSETS.legacy[zh?'zh':'en']}">`+
 box(3,46,403,219,'','',0,'background:#050d12')+btn(313,24,81,21,'go:gate','iGate','ac')+btn(397,24,81,21,'go:setup',T('设置','Setup'))+
 title(12,67,390,32,T('原 APRS 面板','APRS panel'),18,'section')+
 title(12,113,390,32,T('发射关闭 · 模拟操作','TX off · Simulation'),16,'warm')+
 btn(12,170,136,52,'go:rx',tab('rx'))+btn(154,170,138,52,'go:map',tab('map'))+btn(408,47,70,181,'old',T('原功能','Legacy'),'gray',14)+btn(408,230,70,36,'exit',icon('back'),'arrow')
}
function render(){
 lcd.dataset.page=s.page;
 const fn=({alerts:alertPage,msgtools:mailTools,outbox,receipt,home,quick,gate,services:gate,setup,rx:list,messages:list,stations:list,map:mapView,detail,beacon:compose,compose,ask:askUI})[s.page]||simple;
 lcd.innerHTML=s.keyboard?.id==='body'?keyboard():fn()+(s.keyboard?keyboard():'');
}
function text(id,v){$(id).textContent=v}
function knobsInfo(){
 if(s.pop)return T('点详情查看原始报文，按 EXIT 暂时收起。主页橙色 ▶ 可重开来信，绿色 ▶ 可查看最近的位置。','Details opens the packet. EXIT leaves a message unread. Reopen with ▶ above the VFO.')
 if(s.page==='ask'&&s.ask==='relay')return T('点单向或双向后确认。试试「定向下行」和「非本地下行」，到网络服务查看统计。','Choose a direction and confirm. Try IS to local and IS to distant, then open Services for counters.')
 if(s.page==='receipt'||s.page==='outbox')return T('用下方快进 30 秒观察同编号重发，或注入 ACK 和 REJ。未确认时可以取消。','Skip 30 s to see the same ID retry. Inject an ACK or REJ, or cancel while pending.')
 if(s.page==='alerts')return T('选显示时间，返回主页后点新来信。只关闭弹窗会保留未读标记。','Choose a duration and return home. Inject New mail. Dismissing it leaves the unread mark.')
 if(s.page==='msgtools')return T('先选接收和发射，再单独确认自动回执。仅接收时可查看来信和设置弹窗。','Enable RX + TX, then confirm Automatic ACK separately. Alerts and the inbox work in RX only.')
 if(s.keyboard)return s.keyboard.id==='pass'?T('仅在模拟键盘输入 12345 演示验证成功，留空为只读。请勿输入真实验证码。','Use 12345 on the simulated keypad or leave it blank for read-only access. Never enter real credentials.'):T('用屏幕键盘输入，确认保存到本页临时状态。EXIT 取消。','Use the on-screen keys. ENT saves in memory only. EXIT cancels.');
 if(s.page==='func1'||s.page==='func2')return T('点第 2 页可直达 APRS 设置和 iGate。本预览只模拟这两个入口。','Select page 2 for APRS or iGate. Only these shortcuts are active here.');
 if(s.page==='quick')return T('点按条目，或用 MULTI 和主旋钮选择，按 MULTI 进入。上下箭头翻页。','Tap a row or turn either knob and press MULTI. The arrows turn pages.');
 if(s.page==='map')return T('单指拖动平移。主旋钮缩放，MULTI 选台。长按右侧定位键半秒展开方向键，轻点定位恢复跟随。','Drag to pan. MAIN zooms. MULTI selects stations. Hold the crosshair for 0.5 s for arrows. Tap it to follow.');
 if(s.page==='home'&&(s.letters.length||s.lastPosition))return T('点 VFO 上方的 ▶ 查看未读或位置。用新来信、重复来信和本地位置包测试。','Tap ▶ above VFO for messages or position. Try New mail, Duplicate and Local RF.');
 if(s.page==='home')return T('按 QUICK 打开快捷菜单。首次使用点「APRS 接收记录 → APRS 设置 → 绑定当前 FM 并接收」，再注入样例。','Press QUICK. Open APRS RX List → APRS Settings → Bind current FM + RX, then inject samples.');
 if(s.page==='gate'||s.page==='services')return T('用模拟码 12345 登录。双向需相同的射频呼号和网络呼号，再启用收发。注入本地位置包后试定向下行。','Use demo code 12345. Two-way needs RX + TX and matching calls. Try Local RF, then IS to local.');
 if(['rx','stations','detail'].includes(s.page))return T('点 RF 切换到 APRS-IS 或合并查看。点有位置的报文，再点地图。台站页可排序和筛选。','Tap RF to change sources. Open a position report and tap Map. Stations offers sorting and filters.');
 if(s.page==='ask')return T('确认只会改变本预览的状态。按 EXIT 可以取消。','Confirmation changes this preview only. Press EXIT to cancel.');
 if(s.page==='setup')return T('绑定使用当前 FM 频率。仅接收是默认值，手动发射权限只在本次开机有效。','Binding uses the current FM frequency. RX only is the default. Manual TX expires on restart.');
 if(s.page==='legacy')return T('这个面板仅演示新增的 iGate 和设置入口。试发结果固定为发射关闭。','This panel demonstrates the iGate and Setup links. Simulated RF always reports TX off.');
 return T('点新建或回复可输入短消息。先在设置允许手动发射。预览始终关闭真实发射。','Compose or reply to a message. Enable manual TX in Settings first. This preview cannot transmit.');
}
function selectField(id,label,opts,value){
 return `<label>${label}<select data-option="${id}" aria-label="${esc(label)}">${opts.map(([key,v])=>`<option value="${key}" ${String(key)===String(value)?'selected':''}>${esc(v)}</option>`).join('')}</select></label>`;
}
function controls(){
 summary26();text('ctitle',s.pop?(s.pop.p.x==null?T('APRS 来信','APRS Message'):T('APRS 位置','APRS Position')):tab(s.page));text('tip',knobsInfo());text('rf',s.rfCount);text('is',s.isCount);text('up',s.gated);text('drop',s.drops);
 text('tag',state());document.querySelector('.blip').style.background=hasIS()?'#26a671':s.online?'#e79c28':'#93a7aa';
 $('inputs').innerHTML=selectField('net',T('模拟网络','Network'),[['ok',T('正常','Normal')],['down',T('WLAN 断开','Wi-Fi off')],['reject',T('验证失败','Denied')],['fail',T('服务器超时','Timeout')]],s.net)+
 selectField('position',T('位置来源','Location'),[['gps',T('GPS 定位','GPS')],['fixed',T('固定坐标','Fixed site')],['saved',T('保存点 · 仅查看','Saved · view only')],['none',T('无定位','No fix')]],s.position)+
 selectField('air',T('FM 信道','FM channel'),[['a','144.640 MHz'],['b','144.800 MHz'],['busy',T('144.640 忙','144.640 busy')],...([144640000,144800000].includes(s.hz)?[]:[['current',(s.hz/1e6).toFixed(3)+' MHz']])],s.busy?'busy':s.hz===144640000?'a':s.hz===144800000?'b':'current')+
 selectField('sd',T('离线底图','Local map'),[['yes',T('示例 O7M','Sample O7M')],['no',T('未安装','Missing')]],s.sd?'yes':'no')+
 selectField('master',T('模拟发射保护','Simulated TX'),[['yes',T('允许演示','Allow demo')],['no',T('锁定','Locked')]],s.master?'yes':'no');
 let key=({map:'map',gate:s.op==='duplex'?'duplex':'gate',services:s.op==='duplex'?'duplex':'gate',rx:'rx',stations:'rx',detail:'rx',compose:'message',beacon:'message',messages:'message',alerts:'alerts',home:s.letters.length?'alert':'',receipt:'delivery',outbox:'delivery',msgtools:'message'})[s.page];
 if(s.page==='ask'&&s.ask==='relay')key='duplex';
 document.querySelectorAll('#launchers button').forEach(b=>b.classList.toggle('active',b.dataset.op==='preset:'+key));
 $('dial').querySelector('[role=slider]').setAttribute('aria-valuetext',s.page==='map'?s.mpp+' m/px':frequency(s.hz));
}
function chrome(){
 mailActions();
 document.documentElement.lang=zh?'zh-CN':'en';
 text('lang',zh?'EN':'中文');text('reset',T('重置到待机','Reset radio'));
 text('heading',T('APRS 来信与双向网关','APRS messages and two-way iGate'));
 text('subtitle',T('点主页小箭头重看来信，或从 QUICK 进入收件箱。旋钮支持拖动和鼠标滚轮。','Tap ▶ to reopen a packet or press QUICK for the inbox. Drag or scroll either knob.'));
 text('demo',T('离线模拟 · 无发射','OFFLINE · NO RF'));
 text('demos',T('载入演示场景','Load a demo'));text('input',T('模拟输入','Simulation'));
 $('launchers').innerHTML=[['alert',T('来信弹窗','New mail')],['delivery',T('回执与重发','Retry / ACK')],['duplex',T('双向网关','Two-way')],['alerts',T('弹窗设置','RX Alert')],['message',T('收发件箱','Messages')],['gate',T('网关连接','Login')],['rx',T('接收与台站','RX list')],['map',T('离线地图','Map')]].map(([k,v])=>`<button data-op="preset:${k}">${icon(k)}${v}</button>`).join('');
 text('feed',T('注入样例报文','Inject packets'));text('fast',T('快进 10 分钟','Skip 10 min'));text('upload',T('上行','Up'));text('dropped',T('过滤','Filtered'));
 text('foot',T('所有呼号、报文和地图均为演示数据。切换场景会重载样例。页面不联网，不写卡，不控制电台。','All calls, packets and streets are synthetic. Demos reload the sample state. No network, SD writes or radio access.'));
 text('notes',T('预览范围与操作说明','Scope and controls'));
 text('details',T('重置到待机后，按 QUICK 从关闭状态开始。点主旋钮或用方向键调整列表，按 MULTI 进入，ESC 返回。绿色台标来自 RF，浅蓝色来自网络，黄色为 iGate 符号。模拟网络只验证演示数字 12345，真实电台需要合法呼号对应的 APRS-IS 验证码。快进会推进回执、重发和位置发布。演练区的模拟发射保护仅用于测试成功和拒绝场景。真实电台的发射开关、台架保护与通信质量不能在本页验证。预览只覆盖本次更新，旧菜单仅保留相关入口。','Reset starts in FM standby with monitoring off. Use QUICK, arrow keys, Enter and Escape. Mint indicates RF, blue the network, amber an iGate symbol. The fake server accepts 12345 only. Real radios need their own APRS-IS passcode. Skipping time advances delivery and position timers. Simulated TX tests permission responses only. Only the new functions and related legacy shortcuts are simulated. No RF, hardware or network validation.'));
}
function draw(){render();controls()}
function updateKnobs(){for(const k of ['multi','dial'])document.querySelector('#'+k+' .black').style.transform='rotate('+angles[k]+'deg)'}
function zoom(v){s.mpp=clamp(v>0?Math.floor(s.mpp/2):s.mpp*2,1,30720);render()}
function pan(dx,dy){s.x=clamp(s.x+dx*s.mpp/30,-50000,50000);s.y=clamp(s.y+dy*s.mpp/30,-50000,50000);s.follow=false;s.selected='';render()}
function turn(id,n){
 angles[id]+=n*(id==='dial'?22:32);updateKnobs();if(s.keyboard)return;
 if(s.pop)dismiss();
 if(s.page==='outbox'){s.sel=clamp(s.sel+n,0,Math.max(0,s.outbox.length-1));render();return}
 if(s.page==='ask'&&s.ask==='relay'){s.gateMode=clamp(s.gateMode+n,0,2);render();return}
 if(s.page==='map'){
   if(s.help)return;
   if(id==='dial')zoom(n);
   else{
     const st=mapStations();if(!st.length)return note(T('当前范围没有台站','No visible stations'));
     let i=st.findIndex(p=>p.call===s.selected);if(i<0)i=n>0?-1:0;
     s.selected=st[(i+n+st.length)%st.length].call;render()
   }
 }else if(s.page==='ask'&&s.ask==='auto'){minutesList(n)
 }else if(['quick','rx','messages','stations'].includes(s.page)){
   s.sel=clamp(s.sel+n,0,Math.max((s.page==='quick'?quickList():rows()).length-1,0));render()
 }else if(s.page==='home'){
   s.hz=clamp(s.hz+n*5000,144000000,148000000);s.busy=false;if(!watch())stopRF();draw()
 }
}
function disconnect(clear=true){
 clearTimeout(connectionTimer);s.queue=s.queue.filter(q=>q.kind!=='down');s.phase='off';s.relay=s.online=false;s.period=0;
 if(clear){s.pass=s.near=false}
}
function connect(recover=false){
 clearTimeout(connectionTimer);
 s.queue=s.queue.filter(q=>q.kind!=='down');
 if(!recover){s.relay=0;s.period=0}
 else if(s.relay===2)s.relay=1;
 s.online=true;
 const setPhase=p=>{s.phase=p;draw()};
 if(s.net==='down')return setPhase('wait');
 setPhase('tcp');
 connectionTimer=setTimeout(()=>{
   if(s.net==='fail'){
    setPhase('retry');s.retryAt=tick()+30;
    connectionTimer=setTimeout(()=>{if(s.online)connect(true)},30000);return
   }
   setPhase('login');
   connectionTimer=setTimeout(()=>{
    if(s.pass&&(s.pass==='bad'||s.net==='reject')){disconnect();setPhase('denied');return}
    setPhase(s.pass?'ok':'read')
   },490)
 },480)
}
function change(id,v){
 if(id==='net'){s.net=v;if(s.online)connect(true)}
 if(id==='air'&&v!=='current'){s.hz=v==='b'?144800000:144640000;s.busy=v==='busy'}
 if(id==='sd')s.sd=v==='yes';
 if(id==='master')s.master=v==='yes';
 if(!watch()||!s.master)stopRF();
 if(id==='position'){s.position=v;if(s.follow&&loc())[s.x,s.y]=loc()}
 draw()
}
function inject(){
 let a=watch(),b=hasIS()&&s.near&&validPos();
 if(!a&&!b)return note(T('请先绑定当前 FM 并接收，或连接并订阅附近台站','Bind FM and enable RX, or connect and subscribe nearby'));
 const frame=s.slot%2?[6,7,8]:[2,3,4,5,0];
 frame.forEach(i=>{let p=sample[i];if(p[6]==='IS'?b:a)packet(p)});
 if(s.relay&&verified()&&a){packet(sample[frame[0]]);s.drops++}
 s.slot++;draw();note(T('已注入样例报文，仅在本页有效','Sample packets added locally'))
}
function minutesList(n){const k=[0,10,30,60];s.interval=k[clamp(k.indexOf(s.interval)+n,0,3)];render()}
function fast(){
 jump(600);
 if(s.phase==='retry')connect(true);
 if(s.period&&verified()&&validPos()&&tick()>=s.next){s.posts++;s.postAt=tick();s.next=tick()+60*s.period}
 s.altX=(s.altX+16)%55;
 if(s.follow&&loc())[s.x,s.y]=loc();
 draw();note(T('模拟快进 10 分钟 · 发布 '+s.posts,'Skipped 10 min · Posts '+s.posts))
}
function validCall(v){return /^(?=[A-Z0-9]*[A-Z])(?=[A-Z0-9]*[0-9])[A-Z0-9]{3,6}(-([0-9]|1[0-5]))?$/.test(v)&&!v.startsWith('N0CALL')}
function edit(id){s.keyboard={id,v:id==='pass'||id==='radius'?'':s[id]};draw()}
function enter(){
 let {id,v}=s.keyboard;s.keyboard=null;
 if(id==='pass'){
  if(v&&Number(v)>32767){draw();return note(T('验证码范围为 0 至 32767','Passcode range 0 to 32767'))}
  disconnect(false);s.pass=!v?false:v==='12345'?'ok':'bad';
 }else if(id==='radius'){
  if(Number(v)<1||Number(v)>500){draw();return note(T('请输入 1 至 500 km','Enter 1 to 500 km'))}
  s.radius=Number(v);
 }else{
  if(id!=='body'&&!validCall(v)&&!(id==='rfcall'&&!v)){draw();return note(T('请输入有效呼号和 SSID','Enter a valid call and SSID'))}
  if(id==='user')disconnect();
  if(id==='rfcall'&&s.rfcall!==v)stopRF();
  s[id]=v;
 }
 draw()
}
function ask(id){s.ask=id;show('ask')}
function verify(){if(verified())return true;note(T('需要已验证的 APRS-IS 连接','Verified APRS-IS login required'));return false}
function requireRX(){if(watch())return true;note(T('请在绑定的 FM 频率启用接收','Enable RX on the bound FM channel'));return false}
function positionOK(){if(validPos())return true;note(T('需要 GPS 定位或选用固定坐标','Select a fixed site or get a GPS fix'));return false}
function rfOK(){
 if(!s.manual){note(T('请在 APRS 设置允许手动发射','Enable manual TX in APRS Settings'));return false}
 if(!requireRX())return false;
 if(s.busy){note(T('信道忙','Channel busy'));return false}
 if(!s.rfcall){note(T('请先设置本机射频呼号','Set the RF call first'));return false}
 if(s.page==='beacon')return positionOK();
 if(!s.dest||s.dest===s.rfcall||!s.body.trim()||/^(ack|rej|\?|PARM\.|UNIT\.|EQNS\.|BITS\.)/.test(s.body)){note(T('请检查对方呼号和正文','Check recipient and text'));return false}
 return true
}
function accept(){
 let a=s.ask;back();
 switch(a){
  case 'connect':connect();return;
  case 'near':s.near=true;break;
  case 'relay':
   if(s.gateMode&&(!verify()||!requireRX()))return;
   if(s.gateMode===2&&!mailReady(true))return;
   s.relay=s.gateMode;if(s.relay!==2)s.queue=s.queue.filter(q=>q.kind!=='down');break;
  case 'ackMode':if(!mailReady())return;s.autoAck=true;break;
  case 'clearSent':s.outbox=s.outbox.filter(awaiting);s.sel=0;break;
  case 'withdraw':if(awaiting(s.row))s.row.state='cancel';break;
  case 'manual':if(requireRX())s.manual=true;else return;break;
  case 'auto':if(s.interval&&(!verify()||!positionOK()))return;s.period=s.interval;s.next=tick()+s.period*60;break;
  case 'post':if(!verify()||!positionOK())return;if(tick()-s.postAt<60)return note(T('位置发布间隔至少 60 秒','Wait 60 s between position posts'));s.postAt=tick();s.posts++;break;
  case 'send':
    if(!rfOK())return;
    if(s.page==='compose'){if(mailReady())outgoing();return}
    show('legacy',true);note(T('模拟发射保护 · 发射关闭','Simulated interlock · TX off'));return
 }
 draw()
}

function act(cmd){
 if(!cmd)return;
 const [op,v]=cmd.split(':');
 if(op==='lang'){zh=!zh;chrome();draw();return}
 if(op==='reset')return preset('none');
 if(op==='preset')return preset(v);
 if(op==='feed')return inject();
 if(op==='fast')return fast();
 if(op==='exit')return back();
 if(op==='jump'||op==='stim')return actionMail(op,v);
 if(s.pop){if(op==='alert')return actionAlert(v);dismiss()}
 if(s.keyboard){
  const q=s.keyboard,limit=q.id==='pass'?5:q.id==='radius'?3:q.id==='body'?67:9;
  if(op==='case')q.lower=!q.lower;
  if(op==='ent')return enter();
  if(op==='del')q.v=q.v.slice(0,-1);
  if(q.v.length<limit){if(op==='space'&&q.id==='body')q.v+=' ';if(op==='input'&&(!(q.id==='pass'||q.id==='radius')||/\d/.test(v)))q.v+=v}
  render();return
 }
 if(actionMail(op,v))return;
 switch(op){
 case 'multi':case 'dial':return turn(op,Number(v));
 case 'push':if(s.page==='quick')return act('quickitem:'+quickList()[s.sel][0]);
   if(s.page==='map')return act('help');
   if(s.page==='outbox'&&s.outbox.length)return act('sent:'+s.sel);
   if(['rx','messages','stations'].includes(s.page)&&rows().length)return act('row:'+s.sel);return;
 case 'go':show(v);return;
 case 'quickitem':if(v==='old')return act('old');show(v,true);return;
 case 'quick':show(s.page==='quick'?'home':'quick',true);return;
 case 'home':show('home',true);return;
 case 'func':show(['func1','func2'].includes(s.page)?'home':'func1',true);return;
 case 'funcpage':show('func'+v,true);return;
 case 'menu':show(s.page==='menu'?'home':'menu',true);return;
 case 'next':case 'prev':{
  if(s.page==='outbox')return turn('multi',op==='next'?1:-1);
  let n=s.page==='quick'?quickList().length:rows().length;
  s.sel=Math.min(Math.max(0,Math.floor(s.sel/4)+(op==='next'?1:-1)),Math.max(0,Math.ceil(n/4)-1))*4;break}
 case 'bind':stopRF();if(s.bound!==s.hz){s.heard={};s.lastPosition=null}s.bound=s.hz;s.rx=true;s.relay=s.manual=false;break;
 case 'rxen':if(!s.bound)return requireRX();stopRF();s.rx=!s.rx;s.relay=s.manual=false;break;
 case 'source':s.source=(s.source+1)%(s.page==='messages'?4:3);s.sel=0;break;
 case 'sort':s.sort=(s.sort+1)%3;s.sel=0;break;
 case 'filter':s.filter=(s.filter+1)%4;s.sel=0;break;
 case 'row':s.sel=Number(v);s.detail=rows()[s.sel];if(s.detail){s.detail.unread=s.detail.pending=false;return show('detail')}return;
 case 'raw':s.raw=!s.raw;break;
 case 'locate':if(s.detail.x!=null){s.follow=false;s.x=s.detail.x;s.y=s.detail.y;s.selected=s.detail.call}show('map');return;
 case 'pick':s.selected=v;break;
 case 'in':case 'out':return zoom(op==='in'?1:-1);
 case 'west':return pan(-80,0);case 'east':return pan(80,0);case 'north':return pan(0,-55);case 'south':return pan(0,55);
 case 'centre':s.follow=true;s.selected='';if(!loc()){draw();return note(T('请先设置本机位置','Set a position first'))}[s.x,s.y]=loc();break;
 case 'help':s.help=!s.help;s.expanded=false;break;
 case 'edit':edit(v);return;
 case 'server':disconnect();s.server=(s.server+1)%4;break;
 case 'connect':case 'retry':if(op==='connect'&&s.online){disconnect();break}
   if(!validCall(s.user))return note(T('请设置有效呼号和 SSID','Set a valid call and SSID'));return ask('connect');
 case 'relay':if(s.relay||verify()){s.gateMode=s.relay||1;ask(op)}return;
 case 'near':if(s.near){s.near=false;break}return ask(op);
 case 'minutes':if(s.page==='ask'&&s.ask==='auto')s.interval=Number(v);break;
 case 'auto':if(s.period||verify()){s.interval=s.period||10;ask(op)}return;
 case 'post':if(verify())ask(op);return;
 case 'manual':if(s.manual){stopRF();s.manual=false;break}return ask(op);
 case 'forget':disconnect();break;
 case 'accept':return accept();
 case 'new':case 'reply':s.dest=op==='reply'&&s.detail?.source==='RF'?s.detail.call:'';s.body='';return show('compose');
 case 'send':if(rfOK())ask('send');return;
 case 'wifi':change('net',v);back();return;
 case 'poscycle':return change('position',s.position==='gps'?'fixed':'gps');
 case 'old':return note(T('预览仅覆盖本次更新','Outside this preview'));
 }
 draw()
}
function scalePanel(){lcd.style.transform='scale('+($('view').clientWidth/480)+')'}
new ResizeObserver(scalePanel).observe($('view'));scalePanel();
document.addEventListener('change',e=>{let k=e.target.dataset.option;if(k)change(k,e.target.value)});
document.addEventListener('click',e=>{
 const op=e.target.closest('[data-op]')?.dataset.op;
 if(!op)return;
 if(lcd.contains(e.target)&&Date.now()<holdBlock)return;
 act(op)
});
function distance(e,t){return Math.hypot(e.clientX-t.x,e.clientY-t.y)}
lcd.addEventListener('pointerdown',e=>{
 if(s.page!=='map'||e.button!==0||touch)return;
 const op=e.target.closest('[data-op]')?.dataset.op||'';
 if(op==='centre'){
   touch={x:e.clientX,y:e.clientY,kind:'centre',id:e.pointerId};
   holdTimer=setTimeout(()=>{if(!touch)return;touch.held=true;s.expanded=!s.expanded;render()},500);
 }else if(!op||op.startsWith('pick:')){
   touch={x:e.clientX,y:e.clientY,px:e.clientX,py:e.clientY,kind:'drag',op,id:e.pointerId};
 }
});
document.addEventListener('pointermove',e=>{
 if(!touch||touch.id!==e.pointerId)return;let t=touch;
 if(distance(e,t)>4)t.moved=true;
 if(t.moved&&t.kind==='centre')clearTimeout(holdTimer);
 if(t.kind==='drag'&&t.moved&&s.page==='map'&&!s.help){
   const f=480/lcd.getBoundingClientRect().width;pan((t.px-e.clientX)*f,(t.py-e.clientY)*f);t.px=e.clientX;t.py=e.clientY;
 }else if(t.kind==='knob'&&t.moved){
   const n=Math.trunc(((e.clientX-t.px)-(e.clientY-t.py))/14);
   if(n){turn(t.knob,Math.sign(n));t.px=e.clientX;t.py=e.clientY}
 }
});
document.addEventListener('pointerup',e=>{
 if(!touch||touch.id!==e.pointerId)return;const t=touch;touch=null;clearTimeout(holdTimer);
 if(t.kind==='knob'){if(!t.moved&&t.knob==='multi')act('push');return}
 if(t.held||t.moved){holdBlock=Date.now()+80;return}
 if(t.kind==='drag'&&!t.op){if(s.help){s.help=false;render()}else if(s.expanded){s.expanded=false;render()}}
});
document.addEventListener('pointercancel',()=>{touch=null;clearTimeout(holdTimer)});
for(const el of document.querySelectorAll('.rotary')){
 const id=el.dataset.knob;
 el.addEventListener('pointerdown',e=>{if(touch||e.button!==0)return;e.preventDefault();touch={x:e.clientX,y:e.clientY,px:e.clientX,py:e.clientY,kind:'knob',knob:id,id:e.pointerId};el.setPointerCapture(e.pointerId)});
 el.addEventListener('wheel',e=>{e.preventDefault();turn(id,e.deltaY>0?-1:1)},{passive:false});
}
lcd.addEventListener('wheel',e=>{if(s.keyboard)return;e.preventDefault();let map=s.page==='map';turn(map?'dial':'multi',map?(e.deltaY<0?1:-1):(e.deltaY>0?1:-1))},{passive:false});
document.addEventListener('keydown',e=>{
 if(e.target.matches('select,summary')||e.ctrlKey||e.altKey||e.metaKey)return;
 const k=e.key;if(k==='Escape'){e.preventDefault();act('exit');return}
 if(s.keyboard){
  if(k==='Enter')act('ent');else if(k==='Backspace')act('del');else if(k===' ')act('space');else if(s.keyboard.id==='body'&&/^[a-zA-Z0-9.,?\/-]$/.test(k))act('input:'+k);else if(/^[a-zA-Z0-9\/-]$/.test(k))act('input:'+k.toUpperCase());else return;
  e.preventDefault();return;
 }
 if(k==='Enter'&&e.target.matches('button'))return;
 const alias={ArrowDown:'multi:1',ArrowUp:'multi:-1',ArrowLeft:'dial:-1',ArrowRight:'dial:1','+':'dial:1','-':'dial:-1',q:'quick',Q:'quick',Enter:'push'};
 if(alias[k]){e.preventDefault();act(alias[k])}
});
chrome();preset('alert');setInterval(clock26,180);
