#!/usr/bin/env bash
# 构建「应用启动器」单文件便携版
#   依赖：MinGW-w64（g++ / windres）、Python 3
#   产物：dist/应用启动器.exe
set -euo pipefail
cd "$(dirname "$0")"

CXX="${CXX:-g++}"
WINDRES="${WINDRES:-windres}"
PYTHON="${PYTHON:-python}"

mkdir -p build dist

# 1) 生成图标（约 380 KB 的 ICO，内含 9 种尺寸）
[ -f build/app.ico ] || "$PYTHON" tools/make_icon.py

# 2) 编译资源（图标 + 版本信息）
"$WINDRES" -i src/app.rc -o build/app_res.o --include-dir=src --include-dir=build -O coff

# 3) 编译链接（静态链接，产物不依赖 libstdc++/libgcc DLL）
"$CXX" -std=c++17 -O2 -s -municode -mwindows -static \
    -static-libgcc -static-libstdc++ -DUNICODE -D_UNICODE \
    src/main.cpp build/app_res.o -o dist/AppLauncher.exe \
    -lgdiplus -lgdi32 -luser32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid \
    -lcomdlg32 -lcomctl32 -ldwmapi -ladvapi32 -lm

# 4) 改名为中文产品名
"$PYTHON" tools/finalize.py
