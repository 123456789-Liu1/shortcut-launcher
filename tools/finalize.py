# -*- coding: utf-8 -*-
"""把编译产物 dist/AppLauncher.exe 重命名为中文名，方便与产品名一致。

MSYS/Git Bash 向 Windows API 传中文路径时会按当前 ANSI 代码页转码，
直接用 shell mv 容易产生乱码文件名，因此交给 Python 处理。
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIST = os.path.join(ROOT, 'dist')
src = os.path.join(DIST, 'AppLauncher.exe')
dst = os.path.join(DIST, '应用启动器.exe')

if not os.path.exists(src):
    print('missing build output:', src, file=sys.stderr)
    sys.exit(1)

if os.path.exists(dst):
    os.remove(dst)
os.rename(src, dst)
print('output ->', dst, '(%d bytes)' % os.path.getsize(dst))
