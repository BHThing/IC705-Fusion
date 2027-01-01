"""Assemble the portable Windows release. Only verified program files and selected support documents.
Usage: python3 scripts/release_apps.py DESK_EXE P26_SD_ZIP GUIDES_DIR OUT_ZIP
The embedded and stand-alone preview and map tool must be identical.
"""
from pathlib import Path
import hashlib,sys,zipfile,struct,io,json
from zipfile import ZipFile,ZipInfo,ZIP_DEFLATED,ZIP_STORED
root=Path(__file__).resolve().parents[1]
exe,package,guides,dst=map(Path,sys.argv[1:])
def sha(data): return hashlib.sha256(data).hexdigest()
program='IC705-Station-Desk.exe'
prefix='IC705-Station-Desk/'
sd='Fusion/IC705-Fusion-P2.6-SD.zip'
payload={program:exe.read_bytes()}
pe=payload[program]
head=struct.unpack_from('<I',pe,0x3c)[0]
assert pe[:2]==b'MZ' and pe[head:head+6]==b'PE\0\0\x64\x86'
assert struct.unpack_from('<H',pe,head+24+68)[0]==2
assert '1.2.7.0'.encode('utf-16le') in pe or '1.2.7'.encode('utf-16le') in pe
assert package.name==Path(sd).name
payload[sd]=package.read_bytes()
for fn in ('CONTROLS.zh.md','FUSION-SAT.zh.md','FUSION-APRS.zh.md','POWER.zh.md',
           'IC705-Fusion-P2.6-APRS.html','IC705-Fusion-P2.6-Map.html',
           'IC705-Fusion-P2.6-Checklist.html','IC705-Fusion-P2.6-Guide.html'):
    payload['Fusion/'+fn]=(guides/fn).read_bytes()
for short,name in [('map26','Map'),('aprs26','APRS')]:
    content=payload['Fusion/IC705-Fusion-P2.6-'+name+'.html']
    assert content==(root/'web'/(short+'.html')).read_bytes() and content in pe
assert sha(payload[sd])=='cbf66f3525e7b6cd4cadf09aca3ebf60bb9297f6a26b0f2fe0b9dbadd890a05a'
assert payload[sd]==(exe.parent/sd).read_bytes()
with ZipFile(io.BytesIO(payload[sd])) as z:
    assert z.testzip() is None
    base=json.loads((root/'reference/FUSION-SHA256.json').read_bytes())['files']
    cat=json.loads((root/'reference/APPS-P26.json').read_bytes())
    pre='IC705-Fusion-P2.6-SD/'
    for filename in ('IC705-P2-Check.html','README-zh.md','START-HERE.txt','SATS.TXT','SSTV-28.csv','fusion_sat.py'):
        payload['Fusion/'+filename]=z.read(pre+filename)
    assert json.loads(z.read(pre+'FUSION-SHA256.json'))['files']==base and len(base)==48
    assert len(cat)==42 and set(cat)=={s.split('/')[-1] for s in base if s.startswith('IC-705/APPS/')}
    for k,h in base.items():
        b=z.read(pre+k)
        assert sha(b)==h
        if k.startswith('IC-705/APPS/'):assert len(b)==cat[k.split('/')[-1]]['Bytes']
for name in ('Go-LICENSE.txt','README.zh-CN.md'):
    payload[name]=(root/name).read_bytes()
for name in ('Guide.zh-CN.html','IC705-Station-Desk-v1.2.7-Preview.html','TEST-REPORT.zh-CN.md'):
    payload[name]=(guides/name).read_bytes()
payload['START-HERE.txt']=('''IC-705 Station Desk 1.2.7  ·  Windows 10 / 11 x64
APRS、iGate、离线地图与数字模式补件  |  Fusion P2.6

一、更新电脑软件
退出旧版。将下载的 ZIP 全部解压到电脑上的新文件夹，双击 IC705-Station-Desk.exe。
界面由本地服务打开。请保留 EXE 旁的 Fusion 文件夹和内层 SD ZIP，不要把整个电脑版复制到 SD 卡。
本软件为独立开发的未签名测试版。使用前核对发布包 SHA-256，保留原卡备份。

二、从旧版 Fusion 升级
已有可用 ShackBox 启动环境时，先保留原卡。使用正常的 FAT32 卡副本，在软件中打开「安装与恢复 → 安装 Fusion」。
核对盘符和 P2.6，按提示备份、确认写入，完成 48/48 回读后安全弹出。冷启动时选择 Fusion P2.6。
不要通过补件把不同版本混用，也不要将 ZIP 交给 Icom 的 Firmware Update。

三、APRS 与地图
使用指南内有电台按键预览和离线制图。制图文件保存后手动复制到卡上的 SHACKBOX/MAPS 目录。
FM 单工待机按 FUNCTION → 2 → APRS → 绑定当前 FM 并接收。按 QUICK 看台站、地图和 iGate。
QUICK 第 2 页 → APRS 短消息 → 消息工具，设置本台呼号与 SSID。按 EXIT 收起来信，点主页 ▶ 重开。
自动 ACK 和双向网关默认关闭。首次测试请只接收，勿公开本机位置。实际网络使用本人呼号，留空验证码测试只读。详细说明见 Fusion/IC705-Fusion-P2.6-Guide.html。

四、补齐已安装 Fusion P2.6 的缺失应用
1. 在电脑软件中停止串口连接和自动查找。电台正常关机后取出 microSD，插入电脑读卡器。
2. 保持实机模式。等待首页提示，或点左侧「数字模式补件」。先核对盘符和缺件。
3. 点一次「一键补齐 N 个应用」。多张卡有缺件时，先选对卡。写入期间不要拔卡。
4. 等应用 42/42、系统 6/6、共 48/48。可导出补件记录。安全弹出，重新插入电脑，点「重新检测」复核。
5. 再次安全弹出，关机时装回电台。照常启动 Fusion，打开「菜单 → 扩展」检查应用。

补件只向 IC-705/APPS 新增清单里缺少的 BIN。插入时只读，不改已有程序、照片、设置、主程序或引导。
仅支持 Windows 分配了盘符并识别为可移动盘的 FAT32 卡，最大 32 GiB。若提示格式化，请取消。
版本或已有文件不匹配时停止补件。旧版请按指南选择「安装与恢复」完整升级。原厂 1.40 卡不能直接补成 Fusion。
软件不含 Icom 原厂 DAT、驱动或机内引导安装器。随附包与独立下载的 Fusion P2.6 完整 SD ZIP 相同。

五、先试用和查阅资料
Fusion/IC705-Fusion-P2.6-APRS.html      电台界面和按键演练。
Fusion/IC705-Fusion-P2.6-Map.html       制作底图，支持载入文件校验。
Fusion/IC705-Fusion-P2.6-Checklist.html 实机逐项检查，可导出不含呼号或坐标的验收记录。
IC705-Station-Desk-v1.2.7-Preview.html   离线可动预览，含使用指南的电台与地图入口，以及插卡和补件。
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
