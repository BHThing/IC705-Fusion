"""Assemble the portable Windows release. Only verified program files and selected support documents.
Usage: python3 scripts/release_apps.py DESK_EXE ORIGINAL_WIN_1_2_4_ZIP GUIDES_DIR OUT_ZIP
The original package contains the unchanged P2.4 SD ZIP and satellite helper files.
"""
from pathlib import Path
import hashlib,sys,zipfile,struct,io,json
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED,ZIP_STORED
root=Path(__file__).resolve().parents[1]
exe,old,guides,dst=map(Path,sys.argv[1:])
def sha(data): return hashlib.sha256(data).hexdigest()
program='IC705-Station-Desk.exe'
prefix='IC705-Station-Desk/'
sd='Fusion/IC705-Fusion-P2.4-SD.zip'
payload={program:exe.read_bytes()}
pe=payload[program]
head=struct.unpack_from('<I',pe,0x3c)[0]
assert pe[:2]==b'MZ' and pe[head:head+6]==b'PE\0\0\x64\x86'
assert struct.unpack_from('<H',pe,head+24+68)[0]==2
assert '1.2.5.0'.encode('utf-16le') in pe or '1.2.5'.encode('utf-16le') in pe
assert sha(old.read_bytes())=='01415468eaaeed78edfe5d3fe1df858c89fd677aff7921198a143e0e9e6f7646'
with ZipFile(old) as z:
    for fn in ('CONTROLS.zh.md','FUSION-SAT.zh.md','IC705-Fusion-P2.4-Checklist.html','IC705-Fusion-P2.4-SD.zip',
               'IC705-Fusion-P2.4-Screens.html','IC705-P2-Check.html','POWER.zh.md','README-zh.md','SATS.TXT',
               'SSTV-28.csv','START-HERE.txt','fusion_sat.py'):
        name='Fusion/'+fn
        raw=z.read(prefix+name)
        if fn.endswith(('.md','.txt','.html')):raw=raw.replace(b'Station Desk 1.2.4',b'Station Desk 1.2.5')
        payload[name]=raw
assert sha(payload[sd])=='b3c413b49df203a12e3e60c10df9ec26a35d76f213269eba0eff150dc7e5b2cb'
assert payload[sd]==(exe.parent/sd).read_bytes()
with ZipFile(io.BytesIO(payload[sd])) as z:
    assert z.testzip() is None
    base=json.loads((root/'reference/FUSION-SHA256.json').read_bytes())['files']
    cat=json.loads((root/'reference/APPS-P24.json').read_bytes())
    pre='IC705-Fusion-P2.4-SD/'
    assert json.loads(z.read(pre+'FUSION-SHA256.json'))['files']==base and len(base)==48
    assert len(cat)==42 and set(cat)=={s.split('/')[-1] for s in base if s.startswith('IC-705/APPS/')}
    for k,h in base.items():
        b=z.read(pre+k)
        assert sha(b)==h
        if k.startswith('IC-705/APPS/'):assert len(b)==cat[k.split('/')[-1]]['Bytes']
for name in ('Go-LICENSE.txt','README.zh-CN.md'):
    payload[name]=(root/name).read_bytes()
for name in ('Guide.zh-CN.html','IC705-Station-Desk-v1.2.5-Preview.html','TEST-REPORT.zh-CN.md'):
    payload[name]=(guides/name).read_bytes()
payload['START-HERE.txt']=('''IC-705 Station Desk 1.2.5  ·  Windows 10 / 11 x64
数字模式补件  |  Fusion P2.4

一、更新电脑软件
退出旧版。将下载的 ZIP 全部解压到电脑上的新文件夹，双击 IC705-Station-Desk.exe。
界面由本地服务打开。请保留 EXE 旁的 Fusion 文件夹和内层 SD ZIP，不要把整个电脑版复制到 SD 卡。
本软件为独立开发的未签名测试版。使用前核对发布包 SHA-256，保留原卡备份。

二、补齐已安装 Fusion P2.4 的缺失应用
1. 在电脑软件中停止串口连接和自动查找。电台正常关机后取出 microSD，插入电脑读卡器。
2. 保持实机模式。等待首页提示，或点左侧「数字模式补件」。先核对盘符和缺件。
3. 点一次「一键补齐 N 个应用」。多张卡有缺件时，先选对卡。写入期间不要拔卡。
4. 等应用 42/42、系统 6/6、共 48/48。可导出补件记录。安全弹出，重新插入电脑，点「重新检测」复核。
5. 再次安全弹出，关机时装回电台。照常启动 Fusion，打开「菜单 → 扩展」检查应用。

补件只向 IC-705/APPS 新增清单里缺少的 BIN。插入时只读，不改已有程序、照片、设置、主程序或引导。
仅支持 Windows 分配了盘符并识别为可移动盘的 FAT32 卡，最大 32 GiB。若提示格式化，请取消。
版本或已有文件不匹配时停止补件。旧版请按指南选择「安装与恢复」完整升级。原厂 1.40 卡不能直接补成 Fusion。
软件不含 Icom 原厂 DAT、驱动或机内引导安装器。本次没有改动原 Fusion P2.4 SD 程序包。

三、先试用和查阅资料
IC705-Station-Desk-v1.2.5-Preview.html   离线可动预览，可模拟插卡、中断、多卡和校验失败。
Guide.zh-CN.html                         中文图文指南。
TEST-REPORT.zh-CN.md                     电脑测试记录和仍需实机验证的部分。
Fusion/START-HERE.txt                    电台端使用说明，仅在需要时阅读。
SHA256SUMS.txt                           解压目录的文件校验值。

退出时请在左下方点「退出软件」。'''.replace('\n','\r\n')+'\r\n').encode('utf-8-sig')
payload['SHA256SUMS.txt']=''.join(sha(b)+'  '+name+'\n' for name,b in sorted(payload.items())).encode('utf-8')
assert not any(k.endswith('FUSION-SHA256.json') for k in payload)
with ZipFile(dst,'w') as archive:
    for name,b in sorted(payload.items()):
        f=ZipInfo(prefix+name,(2026,12,31,0,0,0))
        f.external_attr=(0o100755 if name==program else 0o100644)<<16
        archive.writestr(f,b,compress_type=ZIP_STORED if name==sd else ZIP_DEFLATED,compresslevel=7 if name!=sd else None)
with ZipFile(dst) as z:assert z.testzip() is None
print(dst.name,len(payload),'files',dst.stat().st_size,'bytes',sha(dst.read_bytes()))
print('PE64',len(pe),sha(pe),'| SD',len(payload[sd]),'bytes, 48/48 hashes verified')
