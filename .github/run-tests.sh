#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026-2027 Igusado
#
# 自己テストを実行する。失敗したら、出力を GitHub の注釈にも書く (注釈はログインしなくても読める)。
# 使い方: run-tests.sh text_editor_test [項目]
set -o pipefail
log=$(mktemp)
"$@" 2>&1 | tee "$log"
status=$?
if [ "$status" -ne 0 ]; then
    # 注釈は長さに限りがあるので、分けて書く。% と改行は決められた形にする
    tr -d '\r' < "$log" | LC_ALL=C awk '
        function flush() { if (text != "") print "::error title=Self test::" text; text = "" }
        { gsub(/%/, "%25"); if (length(text) + length($0) > 3000) flush(); text = text $0 "%0A" }
        END { flush() }'
fi
rm -f "$log"
exit "$status"
