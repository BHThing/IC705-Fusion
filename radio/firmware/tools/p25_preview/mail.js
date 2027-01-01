/* This file models the front panel only. No transport, filesystem or
 * device interfaces. All times are elapsed seconds on the demo clock. */
const inboxCount=()=>s.letters.filter(v=>v.unread).length;
const awaiting=a=>a&&['wait','queued'].includes(a.state);
const totalWaiting=()=>s.outbox.filter(awaiting).length;
const rxAlert=()=>s.page==='home'&&!s.keyboard&&s.mode==='FM'&&(watch()||(!s.rx||hasIS())&&s.letters.length);
const alertName=t=>t===-1?T('不弹窗','Off'):t===0?T('保持','Hold'):t+' s';
function newMail(){
 Object.assign(s,{outbox:[],row:null,number:105,autoAck:false,retry:true,gateMode:1,master:true,upmode:'',down:0,filtered:0,
 ackCount:0,duplicates:0,loss:0,positions:false,timeout:10,pop:null,letters:[],lastPosition:null,quietUntil:0,serial:0,
 cache:{},heard:{},lastPacket:-50,queue:[],muted:0,frame:'',result:'',summary:'',netIDs:{},timerShown:-1});
}
function mailReady(bi=false){
 if(!requireRX())return false;
 if(!s.manual){note(T('请先在 APRS 设置允许收发','Enable RX + TX in APRS Settings'));return false}
 if(!validCall(s.rfcall)||bi&&s.rfcall!==s.user){note(T('请核对射频和网络呼号及 SSID','Check RF and IS calls with SSID'));return false}
 if(s.busy){note(T('信道忙','Channel busy'));return false}
 if(!s.master){note(T('请检查总发射开关','Check master Transmit switch'));return false}
 return true;
}
function stopRF(){
 s.queue=[];s.autoAck=false;if(s.relay===2)s.relay=1;
 for(const r of s.outbox)if(awaiting(r))r.state='cancel';
 if(!watch())s.pop=null;
}
function outgoing(){
 const drop=s.outbox.findLastIndex(r=>!awaiting(r));
 if(s.outbox.length>=4){
   if(drop<0)return note(T('发件箱已满，请先取消一条','Outbox full. Cancel an active message.'));
   s.outbox.splice(drop,1);
 }
 const t=tick();
 s.row={own:s.rfcall,to:s.dest,text:s.body,id:String(++s.number),tries:0,limit:s.retry?5:1,hz:s.hz,
  at:t,due:t,state:'queued',utc:new Date(Date.UTC(2026,11,28,3,12,5)+t*1000).toISOString().slice(0,19).replace('T',' ')};
 s.outbox.unshift(s.row);service(t);
 if(s.page==='compose')[s.page,s.sel]=s.trail.pop()||['messages',0];
 if(s.page!=='outbox')show('outbox');s.sel=0;show('receipt')
}
function service(now){
 let changed=false;
 if(s.pop&&s.pop.until&&now>=s.pop.until){dismiss();changed=true}
 if((!watch()||!s.master||!s.manual)&&(s.autoAck||s.relay===2||totalWaiting())){stopRF();changed=true}
 for(const a of s.outbox){
  if(awaiting(a)&&now>=a.due&&(a.tries>=a.limit||now-a.due>=60)){
    a.state=a.tries?'timeout':'failed';changed=true;
  }
 }
 for(const item of [...s.queue])if(now-item.at>=15||(item.kind==='down'&&(!verified()||s.relay!==2||!eligible(item.rec,now)))){
    s.queue.splice(s.queue.indexOf(item),1);s.loss++;changed=true
 }
 if(watch()&&s.master&&s.manual&&!s.busy&&now-s.lastPacket>=5&&!['map','gps'].includes(s.page)){
  const r=s.outbox.filter(a=>awaiting(a)&&now>=a.due).reverse().sort((a,b)=>a.due-b.due)[0];
  const pending=s.queue.find(a=>a.kind==='ack')||(!r&&s.queue[0]);
  if(pending){
   s.queue.splice(s.queue.indexOf(pending),1);
   if(pending.kind==='ack')s.ackCount++;else s.down++;
   s.frame=pending.frame;s.lastPacket=now;changed=true
  }else if(r){
   r.state='wait';r.tries++;r.due=Math.round(now*1000+30000)/1000;
   s.frame=r.own+'>APZ705::'+r.to.padEnd(9)+':'+r.text+'{'+r.id;
   s.lastPacket=now;changed=true
  }
 }
 if(!s.pop&&rxAlert()&&s.timeout!==-1&&now>=s.quietUntil){
  const next=s.letters.slice().reverse().find(p=>p.pending&&p.unread)||(s.positions&&s.lastPosition?.pending?s.lastPosition:null);
  if(next){openAlert(next,true);changed=true}
 }
 return changed
}
function jump(seconds){
 const t=tick();
 for(let i=1;i<=seconds;i++)service(Math.round((t+i)*1000)/1000);
 s.now+=seconds;
 if(verified()&&s.period&&tick()>=s.next&&validPos()){s.posts++;s.postAt=tick();s.next=tick()+s.period*60}
 draw()
}
function eligible(p,t){
 return t-(s.heard[p.to]??-2000)<1800&&t-(s.heard[p.call]??-2000)>=1800&&
        t-(s.netIDs[p.to]??-4000)>=3600&&![p.to,p.call].includes(s.rfcall)&&s.user===s.rfcall
}
function ingest(p,add){
 const t=tick(),rf=p.source==='RF',me=rf?s.rfcall:s.user;
 if(rf&&watch())s.heard[p.call]=t;
 if(p.x!=null&&rf){
   s.lastPosition=p;p.pending=add&&s.positions&&s.timeout!==-1;
 }
 if(p.kind!=='message')return;
 const control=/^(ack|rej)([A-Za-z0-9]{1,5})$/.exec(p.comment),m=/\{([A-Za-z0-9]{1,5})$/.exec(p.comment);
 if(m){p.id=m[1];p.comment=p.comment.slice(0,m.index)}
 p.control=!!control;p.at=t;
 const fingerprint=p.call+'\\'+p.to+'#'+(p.id||'')+' '+p.comment;
 if(!rf&&s.relay===2&&watch()&&verified()){
   const key='D'+fingerprint;
   if(!eligible(p,t)||t-(s.cache[key]??-40)<30)s.filtered++;
   else{
    s.cache[key]=t;
    s.queue.push({kind:'down',rec:p,at:t,frame:s.rfcall+'>APZ705:}'+p.call+'>APRS,TCPIP,'+s.rfcall+'*::'+p.to.padEnd(9)+':'+p.comment+(p.id?'{'+p.id:'')})
   }
 }
 if(!me||p.to!==me||p.call===me)return;
 if(control){
   if(rf)for(const r of s.outbox){
    if(r.to===p.call&&r.own===me&&r.id===control[2]&&r.hz===s.hz&&r.state==='wait'&&r.tries&&
       (r.tries<r.limit||t<r.due))r.state=control[1]==='ack'?'acked':'rejected';
   }
   return;
 }
 if(s.autoAck&&rf&&p.id&&add&&t-(s.cache['A'+fingerprint]??-30)>=12){
   s.cache['A'+fingerprint]=t;
   s.queue.push({kind:'ack',rec:p,at:t,frame:s.rfcall+'>APZ705::'+p.call.padEnd(9)+':ack'+p.id})
 }
 const prior=s.letters.find(a=>a.fingerprint===fingerprint&&t-a.at<(p.id?1800:30));
 if(prior){
    p.duplicate=true;s.duplicates++;if(rf&&prior.source==='IS'){prior.source='RF';prior.raw=p.raw}
 }else{
    Object.assign(p,{fingerprint,unread:true,pending:add&&s.timeout!==-1,mine:true});
    s.letters.unshift(p);if(s.letters.length>8)s.letters.pop();
 }
}
function inboxPacket(cmd){
 const r=awaiting(s.row)?s.row:s.outbox.find(awaiting);
 if(['is','far','web'].includes(cmd)){
    if(!hasIS())return note(T('请先连接模拟 APRS-IS','Connect to the simulated APRS-IS server'));
    const to=cmd==='web'?s.user:cmd==='is'?'W8TEST-9':'W7FAR-12';
    packet(['K8NET','message',null,null,'MSG','HELLO FROM IS{N'+(++s.serial),'IS',to]);
    if(cmd==='web')s.netIDs.K8NET=tick();
 }else{
   if(!watch())return note(T('请先绑定 FM 频率并接收','Bind the FM frequency and enable RX first'));
   if(cmd==='pos')packet(['W8TEST-9','position',-85,-49,'/>','Mobile station']);
   if(['ack','rej','wrong'].includes(cmd)){
     if(!r)return note(T('没有等待回执的消息','No pending messages'));
     packet([cmd==='wrong'?'N0BAD':r.to,'message',null,null,'MSG',(cmd==='rej'?'rej':'ack')+r.id,'RF',r.own]);
   }
   if(cmd==='new'||cmd==='again'){
    if(!s.rfcall)return note(T('在消息工具设置本机射频呼号','Set the RF call in Message tools'));
    if(cmd==='new'||!s.lastLetter)s.lastLetter=['W8TEST-9','message',null,null,'MSG','MEET ON THE HILL AT 1200 UTC{X'+(++s.serial),'RF',s.rfcall];
    packet(s.lastLetter)
   }
 }
 service(tick());draw()
}
function openAlert(p,automatic=false){
 if(!p||!rxAlert())return;
 p.pending=false;s.pop={p,until:automatic&&s.timeout>0?tick()+s.timeout:0}
}
function dismiss(){s.pop=null;s.quietUntil=tick()+1.25}
function oldest(){return s.letters.slice().reverse().find(p=>p.unread)}
function reopen(){
 const a=s.letters[0],b=s.lastPosition;
 openAlert(oldest()||(b&&(!a||b.seq>a.seq)?b:a));draw()
}
function badge(){
 if(!rxAlert()||!s.letters.length&&!s.lastPosition)return '';
 const n=inboxCount();
 return btn(390,24,84,26,'arrow','▶ '+(n?T('未读 ','MSG ')+n:s.lastPosition?'APRS':'MSG'),n?'unread':'ac',16,T('重开 APRS 弹窗','Open APRS popup'))
}
function compassView(p){
 const home=loc(),d=home?Math.round(Math.hypot(p.x-home[0],p.y-home[1])*30):null;
 const angle=d?Math.round((Math.atan2(p.x-home[0],home[1]-p.y)*180/Math.PI+360)%360):0;
 let svg='<svg aria-hidden="true" width="84" height="84" viewBox="0 0 84 84"><circle cx="42" cy="42" r="41.5" fill="#142232" stroke="#30455c"/>';
 for(let a=0;a<360;a+=30)svg+='<path d="M42 3v5" stroke="'+(a?'#b7c9dc':'#4fe0f6')+'" stroke-width="'+(a%90?1:2)+'" transform="rotate('+a+' 42 42)"/>';
 if(d)svg+='<path d="M42 54V12l-7 12m7-12 7 12" stroke="#ff5353" stroke-width="3" fill="none" transform="rotate('+angle+' 42 42)"/>';
 else svg+='<text x="42" y="46" font-size="16" fill="#b7c9dc" text-anchor="middle">--</text>';
 return box(32,42,84,84,svg+'</svg>')+box(4,127,140,21,d==null?'--':(d<1000?d+' m':(d/1000).toFixed(1)+' km')+'  '+pad(angle,3)+'°','',14)+box(4,148,140,21,esc(hereName().split(' · ')[0]),home?'green':'warm',14)
}
function popup(){
 let p=s.pop.p,pos=p.x!=null,net=p.source==='IS';
 const timer=s.pop.until?Math.ceil(s.pop.until-tick())+' s':'';
 let ui=box(6,6,412,30,'','top')+title(14,7,139,26,pos?T('APRS 位置','APRS Position'):T('APRS 来信','APRS Message'),16,'cyan')+
 title(155,7,79,26,net?'APRS-IS':'RF',16,net?'cyan':'green')+title(234,7,122,26,p.when+' UTC',14,'lite')+box(363,7,48,26,'<span id="seconds">'+timer+'</span>','warm',16);
 if(pos)ui+=compassView(p)+title(151,38,260,32,p.call+'   '+p.symbol,22,'section')+title(151,71,262,24,coords(p.x,p.y),14,'cyan')+box(151,98,256,73,esc(p.comment||'--'),'wrap26 lite',16);
 else ui+=box(13,44,38,28,'<svg viewBox="0 0 38 28" width="38" height="28"><rect x=".6" y=".6" width="36.8" height="26.8" rx="5" fill="#0d3949" stroke="#4fe0f6"/><path d="M2 3l17 12L36 3" fill="none" stroke="#4fe0f6" stroke-width="2"/></svg>')+
 title(59,38,160,32,p.call,22,'section')+title(222,43,191,26,'→ '+p.to+(p.id?'   #'+p.id:''),14,'cyan')+box(14,79,394,92,esc(p.comment),'wrap26',18);
 const key=(x,a,t)=>btn(x,182,97,41,'alert:'+a,t,x===10?'ac':'');
 ui+=key(10,'view',T('详情','Details'))+(pos?key(114,'map',T('地图','Map')):net?key(114,'list',T('收件箱','Inbox')):key(114,'reply',T('回复','Reply')))+
 (pos?(s.letters.length?key(218,'msg',T('来信','Message')):key(218,'list',T('收件箱','Inbox'))):s.lastPosition?key(218,'pos',T('位置','Position')):key(218,'read',T('已读','Read')))+
 btn(322,182,92,41,'exit',icon('back',28),'arrow',16,T('返回','Back'));
 return btn(0,0,480,272,'alert:dismiss','','dim26',16,T('收起','Dismiss'))+box(28,20,424,232,ui,'popup26')
}
function actionAlert(v){
 if(!s.pop)return;
 const p=s.pop.p;dismiss();
 if(v==='msg'||v==='pos'){openAlert(v==='msg'?oldest()||s.letters[0]:s.lastPosition);draw();return}
 if(v==='list'){s.source=3;show('messages',true);return}
 if(v==='map'){s.detail=p;act('locate');return}
 if(['view','reply','read'].includes(v))p.unread=false;
 if(v==='view'||v==='reply'){
  s.detail=p;s.source=p.x==null?3:0;
  s.trail=[[p.x==null?'messages':'rx',0]];s.page='detail';s.raw=false;
  if(v==='reply'&&p.source==='RF')return act('reply')
 }
 draw()
}
function alertPage(){
 let ui=topBand()+title(10,4,225,28,T('APRS 接收弹窗','APRS RX Alert'),18,'section')+
 btn(250,2,104,34,'go:messages',T('收件箱','Inbox'))+btn(359,2,116,34,'go:msgtools',T('消息工具','Tools'),'ac')+
 title(12,44,455,24,T('来信显示时间','Message popup duration'),16,'lite');
 [5,10,15,30,0,-1].forEach((n,i)=>ui+=btn(5+i%3*158,73+Math.floor(i/3)*48,154,44,'duration:'+n,alertName(n),s.timeout===n?'ac':''));
 return ui+btn(5,172,226,43,'positionAlert',T('位置也弹窗','Position alerts')+'   '+toggle(s.positions),s.positions?'ac':'')+
 title(245,170,230,25,T('点主页 ▶ 重开','Home ▶ opens again'),16,'cyan')+title(245,194,230,23,T('关闭后仍保留未读','Unread stays in Inbox'),14,'lite')+
 bar(['go:setup',T('设置','Setup')],['go:gate','iGate'],['go:outbox',T('发件箱','Outbox')])
}
function mailTools(){
 return topBand()+title(10,4,130,28,T('消息工具','Msg tools'),18,'section')+btn(146,2,99,34,'go:alerts',T('弹窗','RX Alert'),'ac')+
 btn(250,2,104,34,'go:messages',T('收件箱','Inbox'))+btn(359,2,116,34,'go:outbox',T('发件箱','Outbox'),'ac')+
 tile(0,'edit:rfcall',T('本机射频呼号','RF call / SSID'),s.rfcall||T('点按输入','Enter call'))+
 tile(1,'manual',T('QUICK 射频权限','QUICK access'),s.manual?T('接收和发射','RX + TX'):T('仅接收','RX only'),s.manual)+
 tile(2,'ackMode',T('自动回复 ACK','Automatic ACK'),toggle(s.autoAck),s.autoAck)+
 tile(3,'autoRetry',T('自动重发','Auto retry'),s.retry?T('30 秒 · 共 5 次','30 s · 5 total'):toggle(0),s.retry)+
 title(11,165,455,23,T('等待 ','Pending ')+totalWaiting()+'      ACK '+s.ackCount+'      '+T('重复 ','Duplicates ')+s.duplicates,16,'cyan')+
 title(11,191,456,24,T('开启回执后，带号来信会触发自动发射','ACK can trigger RF on numbered messages'),14,'warm')+
 bar(['go:setup',T('设置','Setup')],['go:gate','iGate'],['new',T('新建','New')])
}
const delivery=r=>({queued:T('排队中','Queued'),wait:T('等待 ACK','Waiting for ACK'),acked:T('已送达','Delivered'),rejected:T('对方拒绝','Rejected'),timeout:T('超时','Timeout'),cancel:T('已取消','Cancelled'),failed:T('发送失败','Failed')})[r.state];
const tone=r=>awaiting(r)?'warm':r.state==='acked'?'green':r.state==='cancel'?'lite':'danger';
function outbox(){
 let v=topBand()+title(10,5,166,28,T('发件箱','Outbox')+'  '+s.outbox.length+'/4',18,'section')+
 btn(181,2,91,34,'go:messages',T('收件箱','Inbox'))+btn(277,2,90,34,'new',T('新建','New'))+btn(372,2,103,34,'go:msgtools',T('消息工具','Tools'),'ac');
 s.outbox.forEach((r,i)=>{
   let line=title(11,0,128,22,r.to,18,'section')+title(145,1,121,22,'#'+r.id+'  '+r.tries+'/'+r.limit,16,'lite')+title(271,1,189,22,delivery(r),16,tone(r))+
   title(11,21,342,22,r.text,14,'lite')+title(366,21,98,22,r.utc.slice(11),14,'lite');
   v+=btn(5,39+46*i,470,44,'sent:'+i,line,'row'+(s.sel===i?' ac':''))
 });
 if(!s.outbox.length)v+=title(18,71,440,27,T('还没有已发送的消息','Outbox is empty'),18)+title(18,104,443,25,T('保存本次开机最近 4 条记录','Four latest entries since power on'),16,'lite');
 return v+bar(['prev','▲'],['next','▼'],['clearSent',T('清除','Clear')])
}
function waitTitle(r){
 const n=Math.max(0,Math.ceil(r.due-tick()));
 if(r.state==='queued'||r.state==='wait'&&n===0&&r.tries<r.limit)return T('等待空闲信道和发射许可','Waiting for clear channel and TX');
 if(r.state==='wait')return (r.tries<r.limit?T('下次重发','Next retry'):T('等待回执','Awaiting ACK'))+'   '+n+' s';
 if(r.state==='acked')return T('已收到匹配的 ACK 回执','Matching ACK received');
 if(r.state==='rejected')return T('已收到匹配的 REJ 回执','Matching REJ received');
 return delivery(r)
}
function receipt(){
 const r=s.row;
 if(!r)return outbox();
 return topBand()+title(10,3,218,30,T('发件详情','Outbox')+'  #'+r.id,18,'section')+title(252,3,218,30,delivery(r),18,tone(r))+
 title(10,41,461,26,r.own+'  →  '+r.to+'      '+frequency(r.hz)+' FM',16,'cyan')+
 box(10,75,459,78,esc(r.text),'wrap26',16)+title(10,158,459,27,r.utc+' UTC    '+T('次数 ','Tries ')+r.tries+' / '+r.limit,16,'lite')+
 box(10,190,459,25,'<span id="wait26">'+esc(waitTitle(r))+'</span>','leftward '+tone(r),16)+
 bar(['go:outbox',T('发件箱','Outbox')],['go:msgtools',T('消息工具','Tools')],[awaiting(r)?'withdraw':'resend',awaiting(r)?T('取消发送','Cancel TX'):T('再发一条','Resend')])
}
function messagePad(q){
 let v=topBand()+title(12,5,197,26,T('正文','Text')+'   '+q.v.length+'/67',18,'cyan')+btn(232,1,110,35,'case',q.lower?'ABC':'abc')+
 btn(348,1,126,35,'exit',T('取消','Cancel'))+box(12,39,455,21,esc(q.v.slice(-37)),'padInput warm',14);
 [...'1234567890QWERTYUIOPASDFGHJKL/ZXCVBNM-'].forEach((ch,i)=>{
   let c=q.lower?ch.toLowerCase():ch;
   v+=btn(16+i%10*45,60+Math.floor(i/10)*41,42,38,'input:'+c,c)
 });
 return v+btn(376,183,87,38,'del','DEL')+btn(16,225,222,42,'space',T('空格','Space'))+btn(241,225,88,42,'ent','ENT','ac')+['.',',','?'].map((c,i)=>btn(331+i*45,225,42,42,'input:'+c,c)).join('')
}
function actionMail(op,v){
 switch(op){
 case 'stim':inboxPacket(v);return true;
 case 'jump':jump(Number(v));return true;
 case 'arrow':reopen();return true;
 case 'alert':actionAlert(v);return true;
 case 'unread':s.detail.unread=true;s.detail.pending=false;back();return true;
 case 'duration':
    s.timeout=Number(v);
    if(s.timeout===-1){
      s.positions=false;for(let l of s.letters)l.pending=false;
      if(s.lastPosition)s.lastPosition.pending=false
    }
    break;
 case 'positionAlert':
    if(s.timeout===-1)s.timeout=10;
    s.positions=!s.positions;if(s.lastPosition)s.lastPosition.pending=false;
    break;
 case 'ackMode':
    if(s.autoAck){s.autoAck=false;s.queue=s.queue.filter(q=>q.kind!=='ack')}
    else if(mailReady())ask('ackMode');
    else return true;break;
 case 'autoRetry':
    s.retry=!s.retry;
    if(!s.retry)for(let r of s.outbox)if(awaiting(r))r.limit=Math.max(1,r.tries);
    break;
 case 'gateMode':s.gateMode=Number(v);break;
 case 'sent':s.sel=Number(v);s.row=s.outbox[s.sel];if(s.row)show('receipt');break;
 case 'resend':s.dest=s.row.to;s.body=s.row.text;show('compose');break;
 case 'withdraw':if(awaiting(s.row))ask('withdraw');break;
 case 'clearSent':if(s.outbox.length)ask('clearSent');break;
 default:return false;
 }
 draw();return true
}
function mailActions(){
 const actions=[['stim:new',T('新来信','New mail')],['stim:again',T('重复来信','Duplicate')],['stim:pos',T('本地位置包','Local RF')],['stim:web',T('网络来信','IS mail')],
 ['stim:is',T('定向下行','IS to local')],['stim:far',T('非本地下行','IS to distant')],['stim:ack',T('收到 ACK','RX ACK')],['stim:rej',T('收到 REJ','RX REJ')],
 ['stim:wrong',T('错误回执','Wrong ACK')],['jump:10',T('快进 10 秒','+10 s')],['jump:30',T('快进 30 秒','+30 s')],['jump:150',T('快进 150 秒','+150 s')]];
 $('inject26').innerHTML=actions.map(([k,t])=>'<button data-op="'+k+'">'+t+'</button>').join('');
 text('liveTitle',T('报文演练','Packet lab'));text('stateLabel',T('最近模拟发帧','Latest simulated frame'));
}
function summary26(){
 text('rx26',T('未读 ','Unread ')+inboxCount()+'  ·  ACK '+s.ackCount+'  ·  '+T('下行 ','Down ')+s.down+'  ·  '+T('过滤 ','Filtered ')+s.filtered);
 text('out26',s.frame||T('尚未发送。选择演示场景或从 QUICK 开始。','No frames sent. Select a demo or open QUICK.'));
}
function clock26(){
 if(!s.outbox||touch||lcd.querySelector(':active'))return;
 const t=tick();
 if(service(t))draw();
 if($('seconds')&&s.pop&&s.pop.until)text('seconds',Math.max(0,Math.ceil(s.pop.until-t))+' s');
 if($('wait26')&&s.row)text('wait26',waitTitle(s.row))
}
