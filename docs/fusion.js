/* IC-705 Fusion — no network access, no firmware writes. */
'use strict';
(() => {
  const $ = id => document.getElementById(id);
  const el = document.documentElement;
  const labels = {
    idle:['等待选择文件','Ready for a file'],
    info:['识别版本后，自动核对发行包指纹和 48 个卡上文件。','Checks the release fingerprint and all 48 card files.'],
    read:['正在读取文件','Reading file'],
    digest:['正在核验发行包 SHA-256','Checking the release SHA-256'],
    checking:['正在逐项校验','Validating card files'],
    packing:['正在生成并复核两种 ZIP','Verifying both ZIP formats'],
    ok:['校验通过','Verified'],
    ready:['可下载任一格式。先解压到电脑，再把 IC-705 目录复制到备用卡。','Choose a layout. Extract on your computer and copy IC-705 to a spare card.'],
    older:['历史版本，仅供回归对照。请勿与当前版本混装。','Historical version. Do not mix with the current release.'],
    error:['未生成文件','No output created'],
    bad:['此文件与公开版本不匹配。请检查下载是否完整，使用未重新压缩的原始 ZIP。','Unknown or changed file. Check the download and use an unmodified distribution ZIP.'],
    size:['大小超出范围。请选择不超过 40 MiB 的完整发行 ZIP。','Choose a non-empty original release ZIP up to 40 MiB.'],
    noSD:['Station Desk 1.0.0 未内置固件。请另选 SD 压缩包。','Station Desk 1.0.0 contains no firmware. Choose an SD ZIP instead.'],
    browser:['当前环境缺少本地校验功能。请用新版 Chrome 或 Edge 打开 HTTPS 站点或离线文件。','Local checks unavailable. Use recent Chrome or Edge over HTTPS or open the offline file.'],
    one:['一次只能处理一个 ZIP 文件。','Choose one ZIP at a time.'],
    raw:['仅接受已发布的 Fusion ZIP，无法转换原厂 DAT、单独 BIN 或卡镜像。','Only published Fusion ZIPs are supported. Icom DAT, bare BIN and card images cannot be converted.'],
    corrupt:['内部文件或生成结果未通过校验。请重新下载并核对版本。','Validation failed. Check the version and download again.'],
    failed:['无法读取或处理文件。请复制到电脑，使用新版 Edge 或 Chrome 重试。','Unable to read or process this file. Copy it locally and retry in a current Edge or Chrome.'],
    title:['固件转换与界面预览','Converter and previews'],
    input:['输入文件','Input file'], original:['原版 SD 包','Original SD'], card:['卡根目录包','Card root'],
    open:['拖入或选择 ZIP 文件','Drop a ZIP or choose a file'],
    hint:['Windows 完整包、SD 包或本工具生成的卡根目录包','Windows kit, SD package or a card-root ZIP from this tool'],
    select:['选择文件','Choose file'], change:['更换文件','Change file'],
    next:['下一张预览','Next preview'],reset:['恢复主页','Show home screen'],
    screens:['预览画面','Screen previews'], menu:['导航','Navigation'],
    demo:['模拟画面','Preview'], Home:['主页','Home'], Incoming:['来信','Inbox'], Map:['地图','Map']
  };
  let lang = location.hash === '#en' ? 1 : 0;
  let active = 0, token = 0, file = null, result = null;
  let phase = 'idle', note = 'info', count = 0, lastWheel = 0;
  const txt = key => labels[key][lang];
  const shots = [...document.querySelectorAll('[data-screen]')];
  const fileInput = $('file');
  function slide(n) {
    active = (n + shots.length) % shots.length;
    const id = shots[active].dataset.screen;
    shots.forEach((b,i) => b.setAttribute('aria-pressed',String(i===active)));
    $('nextScreen').style.setProperty('--turn',(-27 + active*86)+'deg');
    $('shot').src = 'screens/IC705-Fusion-P2.6-'+id+(lang?'-EN':'')+'.png';
    $('shot').alt = txt('demo')+' · '+txt(id);
  }
  shots.forEach((b,i) => b.addEventListener('click', () => slide(i)));
  ['screen','nextScreen'].forEach(k => $(k).addEventListener('click',()=>slide(active+1)));
  $('resetScreen').addEventListener('click',()=>slide(0));
  $('nextScreen').addEventListener('wheel', ev => {
    ev.preventDefault();
    if (Date.now()-lastWheel > 170) {slide(active + (ev.deltaY>0 ? 1 : -1));lastWheel=Date.now();}
  },{passive:false});
  let startX = null;
  $('screen').addEventListener('touchstart',ev=>{ startX=ev.touches[0].clientX; },{passive:true});
  $('screen').addEventListener('touchend',ev=>{
    if(startX===null) return;
    const delta=ev.changedTouches[0].clientX-startX;
    if(Math.abs(delta)>36){ev.preventDefault();slide(active+(delta<0 ? 1 : -1));}
    startX=null;
  },{passive:false});
  function render(){
    $('filename').textContent=file?file.name:txt('open');
    $('filehint').textContent=file?(file.size/1048576).toFixed(2)+' MiB'+(result?' · '+result.type:''):txt('hint');
    $('pick').textContent=txt(file?'change':'select');
    $('status').textContent=(result ? result.ver+' · ' : '')+txt(phase);
    $('percent').textContent=count+' / 48';
    $('progress').value=count;
    $('detail').textContent=txt(note);
    document.querySelector('.results').classList.toggle('error',phase==='error');
    $('outputs').hidden=$('fingerprints').hidden=!result;
    $('hashes').textContent=result?[['input',result.sha],['original',result.ref.sha256],['card',result.ref.root.sha256]]
      .map(([k,v])=>txt(k)+'\n'+v).join('\n\n'):'';
  }
  function language(){
    el.lang=lang?'en':'zh-CN';
    $('lang').textContent=lang?'中文':'English';
    document.title='IC-705 Fusion · '+txt('title');
    $('screen').setAttribute('aria-label',txt('next'));
    $('nextScreen').setAttribute('aria-label',txt('next'));
    $('resetScreen').setAttribute('aria-label',txt('reset'));
    document.querySelector('nav').setAttribute('aria-label',txt('menu'));
    document.querySelector('.switcher').setAttribute('aria-label',txt('screens'));
    slide(active); render();
  }
  $('lang').addEventListener('click',()=>{lang=1-lang;language();});
  language();
  function releaseLinks(){
    for(const id of ['sdLink','rootLink']){
      const link=$(id);
      if(link.href.startsWith('blob:')) URL.revokeObjectURL(link.href);
      link.removeAttribute('href');
      link.removeAttribute('download');
    }
    result=null;
    $('fingerprints').open=false;
  }
  function bind(id,ref,bytes) {
    const link=$(id);
    link.href=URL.createObjectURL(new Blob([bytes],{type:'application/zip'}));
    link.download=ref.file;
  }
  function reset(){
    ++token;
    releaseLinks();
    phase='idle';note='info';count=0;file=null;
    fileInput.value='';render();
  }
  $('clear').addEventListener('click',()=>{reset();$('pick').focus();});
  $('pick').addEventListener('click',()=>fileInput.click());
  fileInput.addEventListener('change',()=>{if(fileInput.files.length) begin([...fileInput.files]);});
  const drop=$('drop');
  ['dragover','drop'].forEach(type=>window.addEventListener(type,ev=>ev.preventDefault()));
  drop.addEventListener('dragover',ev=>{ev.preventDefault();drop.classList.add('dragging');});
  drop.addEventListener('dragleave',ev=>{if(!drop.contains(ev.relatedTarget))drop.classList.remove('dragging');});
  drop.addEventListener('drop',ev=>{
    ev.preventDefault();drop.classList.remove('dragging');
    begin([...ev.dataTransfer.files]);
  });
  const sha=async data=>Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',data)),
        b=>b.toString(16).padStart(2,'0')).join('');
  function require(ok,reason='corrupt'){if(!ok) throw new Error(reason);}
  const view=a=>new DataView(a.buffer,a.byteOffset,a.byteLength);
  const u16=(a,p)=>view(a).getUint16(p,true);
  const u32=(a,p)=>view(a).getUint32(p,true);
  const set16=(a,p,n)=>view(a).setUint16(p,n,true);
  const set32=(a,p,n)=>view(a).setUint32(p,n,true);
  const utf8=new TextDecoder('utf-8',{fatal:true});
  const encode=new TextEncoder();
  // Called exclusively for a complete ZIP matching the trusted catalog.
  function records(a,prefix,ref){
    const end=a.length-22;
    require(end>=0 && u32(a,end)===0x06054b50 && !u32(a,end+4) && !u16(a,end+20));
    const total=u16(a,end+10),start=u32(a,end+16),rows=new Map();
    require(total===ref.count && total===u16(a,end+8) && start+u32(a,end+12)===end);
    let at=start,last=0;
    for(let i=0;i<total;i++){
      const c=a.subarray(at,at+46),n=u16(c,28),offset=u32(c,42);
      require(u32(c,0)===0x02014b50 && !u32(c,30) && !u16(c,34) && offset===last);
      const l=a.subarray(offset,offset+30);
      require(u32(l,0)===0x04034b50 && u16(l,8)===8 && !u16(l,6) && !u16(l,28));
      require(l.subarray(4,28).every((v,k)=>v===c[6+k]));
      const name=utf8.decode(a.subarray(at+46,at+46+n));
      require(name.startsWith(prefix) && name===utf8.decode(a.subarray(offset+30,offset+30+n)));
      const path=name.slice(prefix.length);
      require(/^[A-Za-z0-9._/-]+$/.test(path) && !path.split('/').some(s=>!s || s==='.' || s==='..') && !rows.has(path));
      const dataPos=offset+30+n;
      last=dataPos+u32(l,18);
      require(last<=start && u32(l,22)<8*1024*1024);
      rows.set(path,{l,c,bytes:a.subarray(dataPos,last)});
      at+=46+n;
    }
    require(at===end && last===start);
    return {rows,tail:a.subarray(end)};
  }
  function layout(zip,prefix,size){
    const out=new Uint8Array(size);
    const blocks=[];
    let pos=0;
    for(const [path,r] of zip.rows){
      const name=encode.encode(prefix+path),l=r.l.slice(),c=r.c.slice();
      set16(l,26,name.length);set16(c,28,name.length);set32(c,42,pos);
      for(const chunk of [l,name,r.bytes]){out.set(chunk,pos);pos+=chunk.length;}
      blocks.push(c,name);
    }
    const start=pos;
    for(const chunk of blocks){out.set(chunk,pos);pos+=chunk.length;}
    const tail=zip.tail.slice();
    set32(tail,12,pos-start);set32(tail,16,start);
    require(pos+22===out.length);
    out.set(tail,pos);return out;
  }
  async function inflate(r){
    require(r);
    const raw=new Blob([r.bytes]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
    const bytes=await new Response(raw).arrayBuffer();
    require(bytes.byteLength===u32(r.l,22));
    return bytes;
  }
  async function begin(files){
    reset();
    const id=token;
    const current=()=>require(id===token,'cancelled');
    try{
      require(files.length===1,'one');
      file=files[0];
      require(!/\.(?:dat|bin|img|iso)$/i.test(file.name),'raw');
      require(file.size>0 && file.size<=40*1048576,'size');
      require(globalThis.crypto?.subtle && globalThis.DecompressionStream,'browser');
      try{new DecompressionStream('deflate-raw');}catch{throw new Error('browser');}
      phase='read';note='digest';render();
      const data=new Uint8Array(await file.arrayBuffer());current();
      const signature=await sha(data);current();
      let sd=null,root=null,version=null,type='';
      for(const [v,r] of Object.entries(FUSION_RELEASES.sd)){
        if(signature===r.sha256){version=v;type='SD ZIP';sd=data;break;}
        if(signature===r.root.sha256){version=v;type='CardRoot ZIP';root=data;break;}
      }
      if(!version){
        const d=Object.entries(FUSION_RELEASES.desk).find(([,r])=>signature===r.sha256);
        require(d,'bad');require(d[1].sd,'noSD');
        version=d[1].sd;type='Station Desk '+d[0];
        const start=d[1].offset;
        sd=data.subarray(start,start+FUSION_RELEASES.sd[version].size);
      }
      const ref=FUSION_RELEASES.sd[version];
      if(!sd)sd=layout(records(root,'',ref),ref.prefix,ref.size);
      require(sd.length===ref.size && await sha(sd)===ref.sha256);
      current();
      const zip=records(sd,ref.prefix,ref);
      const manifest=await inflate(zip.rows.get('FUSION-SHA256.json'));
      require(await sha(manifest)===ref.manifest);
      const expected=JSON.parse(utf8.decode(manifest)).files;
      const keys=Object.keys(expected);
      require(keys.length===48 && keys.filter(s=>s.startsWith('IC-705/APPS/')).length===42);
      require([...zip.rows.keys()].filter(s=>s.startsWith('IC-705/')).length===48);
      current();phase='checking';note='info';render();
      for(const path of keys){
        current();require(path.startsWith('IC-705/'));
        const value=await sha(await inflate(zip.rows.get(path)));
        current();require(value===expected[path]);
        ++count;
        if(count%3===0)render();
      }
      phase='packing';note='packing';render();
      if(!root)root=layout(zip,'',ref.root.size);
      require(root.length===ref.root.size && await sha(root)===ref.root.sha256);
      current();
      bind('sdLink',ref,sd);bind('rootLink',ref.root,root);
      result={ver:version,type,ref,sha:signature};
      phase='ok';note=version==='P2.6'?'ready':'older';render();
    }catch(error){
      if(id!==token)return;
      releaseLinks();
      phase='error';count=0;note=Object.hasOwn(labels,error.message)?error.message:'failed';
      render();
    }
  }
})();
