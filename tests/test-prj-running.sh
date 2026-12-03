#!/bin/bash

# SPDX-FileCopyrightText: 2023-2026 UnionTech Software Technology Co., Ltd.
#
# SPDX-License-Identifier: GPL-3.0-or-later

export builddir=build
export reportdir=build-ut
scriptdir=$(cd $(dirname $0); pwd)
export projectdir=$(cd "$scriptdir/.."; pwd)

rm -r $builddir
rm -r ../$builddir
rm -r $reportdir
rm -r ../$reportdir
mkdir ../$builddir
mkdir ../$reportdir
cd ../$builddir
#编译
cmake -DCMAKE_BUILD_TYPE=Debug -DCMAKE_SAFETYTEST_ARG="CMAKE_SAFETYTEST_ARG_ON" ..
make -j$(nproc)
#生成asan日志和ut测试xml结果
export ASAN_OPTIONS=${ASAN_OPTIONS:-abort_on_error=0:detect_leaks=0}

# 运行测试并生成 gtest XML 报告
# libvlc 运行期插件缺失时 libvlc_new() 返回 NULL，后续
# libvlc_set_user_agent(NULL) SEGV 终止整个测试进程（#608：
# 149 用例后 VlcPlayerUT 崩溃，gcda 不落盘，覆盖率归零）。
# UT 容器为 root，缺则自动补装（已装则跳过）。
if ! dpkg -s vlc-plugin-base >/dev/null 2>&1; then
    echo ">>> installing vlc-plugin-base"
    apt-get update -qq && apt-get install -y -qq vlc-plugin-base \
        || { echo "ERROR: failed to install vlc-plugin-base" >&2; exit 1; }
fi
GTEST_XML_DIR="$projectdir/$builddir/report"
mkdir -p "$GTEST_XML_DIR"
set +e
# Qt6 WebEngine 运行时组件缺失会导致 Web 用例 SIGABRT，
# 进程异常终止时 gcov 数据不落盘，全部用例覆盖率丢失。
# UT 容器为 root，缺失则自动补装（已装则跳过）。
if ! [ -x /usr/lib/qt6/libexec/QtWebEngineProcess ]; then
    echo ">>> installing libqt6webenginecore6-bin"
    apt-get update -qq && apt-get install -y -qq libqt6webenginecore6-bin \
        || { echo "ERROR: failed to install libqt6webenginecore6-bin" >&2; exit 1; }
fi
# UT 容器以 root 运行，Chromium 沙箱检查（Running as root without
# --no-sandbox）会 exit(1) 直接终止测试进程（#605：733 用例只跑 72 个），
# 禁用 WebEngine 沙箱保证全部用例可执行。
QTWEBENGINE_DISABLE_SANDBOX=1 ./tests/deepin-voice-note-test --gtest_output="xml:$GTEST_XML_DIR/report_deepin-voice-note.xml"
test_exit_code=$?
set -e

workdir=$(cd ../$(dirname $0)/$builddir; pwd)

mkdir -p report
#统计代码覆盖率并生成html报告
# CI 镜像 lcov 为 2.x：对 gcov 计数器与源码不一致（inconsistent/mismatch）
# 直接报错中断，任一阶段失败都会导致覆盖率无法产出。
# 因此每一步 lcov/genhtml 都需要带上 --ignore-errors
# （lcov 1.x 不支持 --ignore-errors，保持原行为）。
LCOV_MAJOR=$(lcov --version 2>/dev/null | grep -oE '[0-9]+(\.[0-9]+)+' | head -1 | cut -d. -f1)
LCOV_IGN=""
if [ "${LCOV_MAJOR:-0}" -ge 2 ]; then
    LCOV_IGN="--ignore-errors inconsistent,mismatch,unused"
fi

lcov $LCOV_IGN -d $workdir -c -o ./coverage.info

lcov $LCOV_IGN --extract ./coverage.info '*/src/*' -o ./coverage.info

lcov $LCOV_IGN --remove ./coverage.info '*/tests/*' -o ./coverage.info

genhtml $LCOV_IGN -o ./html ./coverage.info

mv ./html/index.html ./html/cov_deepin-voice-note.html
#对asan、ut、代码覆盖率结果收集至指定文件夹
cp -r html ../$reportdir/
cp -r report ../$reportdir/
cp asan*.log* ../$reportdir/asan_deepin-voice-note.log 2>/dev/null || true

# 生成摘要 JSON
echo "==> Generating summary JSON: $projectdir/$reportdir/ut-summary.json"

python3 "$scriptdir/gen-ut-summary.py"

exit $test_exit_code
