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
./tests/deepin-voice-note-test --gtest_output="xml:$GTEST_XML_DIR/report_deepin-voice-note.xml"
test_exit_code=$?
set -e

workdir=$(cd ../$(dirname $0)/$builddir; pwd)

mkdir -p report
#统计代码覆盖率并生成html报告
lcov -d $workdir -c -o ./coverage.info

lcov --extract ./coverage.info '*/src/*' -o ./coverage.info

lcov --remove ./coverage.info '*/tests/*' -o ./coverage.info

genhtml -o ./html ./coverage.info

mv ./html/index.html ./html/cov_deepin-voice-note.html
#对asan、ut、代码覆盖率结果收集至指定文件夹
cp -r html ../$reportdir/
cp -r report ../$reportdir/
cp asan*.log* ../$reportdir/asan_deepin-voice-note.log 2>/dev/null || true

# 生成摘要 JSON
echo "==> Generating summary JSON: $projectdir/$reportdir/ut-summary.json"

python3 "$scriptdir/gen-ut-summary.py"

exit $test_exit_code
