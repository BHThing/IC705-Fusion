"""Package the stand-alone Go project only. Never include radio images or local reports."""
from pathlib import Path
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED
import hashlib,sys
src=Path(__file__).resolve().parents[1]
dst=Path(sys.argv[1])
files=[*src.glob('*.go')]
for path in ('go.mod','Go-LICENSE.txt','desktop_windows_amd64.syso','README.zh-CN.md','BUILD.zh-CN.md','build.ps1'):
    files.append(src/path)
for path in ('winres/*','web/*','reference/*.json','tests/*.py','scripts/*.py','scripts/*.sh'):
    files.extend(f for f in src.glob(path) if f.is_file() and not f.name.startswith('.'))
prefix='IC705-Station-Desk-Source-v1.2.2/'
with ZipFile(dst,'w') as archive:
    checks=[]
    for f in sorted(files):
        assert not f.is_symlink() and f.is_file() and f.suffix not in ('.dat','.exe','.zip','.BIN','.LOG')
        short=f.relative_to(src).as_posix()
        data=f.read_bytes()
        checks.append(hashlib.sha256(data).hexdigest()+'  '+short)
        info=ZipInfo(prefix+short,(2026,12,30,0,0,0))
        info.external_attr=(0o100755 if short.endswith('.sh') else 0o100644)<<16
        archive.writestr(info,data,compress_type=ZIP_DEFLATED,compresslevel=9)
    info=ZipInfo(prefix+'SOURCE-SHA256.txt',(2026,12,30,0,0,0))
    info.external_attr=0o100644<<16
    archive.writestr(info,('\n'.join(checks)+'\n').encode('utf-8'),compress_type=ZIP_DEFLATED)
print(len(files),'project files verified and included')

