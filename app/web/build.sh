#!/bin/sh
# VITXLIE for the browser. FM1BASE: a checkout of charlesvestal/fm1-base; LD: lld as wasm-ld
set -e
cd "$(dirname "$0")/.."
C=${FM1BASE:-/home/claude/x/charles}; LD=${LD:-/home/claude/bin/wasm-ld}
clang --target=wasm32 -O2 -ffreestanding -fno-builtin -nostdlib -std=gnu11 -Wno-everything -fuse-ld=$LD -Wl,--no-entry -Wl,-z,stack-size=65536 -Wl,--initial-memory=2097152 -Iweb/inc -I. -I$C/include -I$C/lib -I$C/device -Ibuild/gen web/web.c -o web/vitxlie.wasm
[ -n "$WASM_ONLY" ] && ls -l web/vitxlie.wasm && exit 0
python3 - <<'P'
import base64
h=open('web/page.html').read().replace('/*PANEL*/',open('web/fm1panel.inline.js').read()).replace('/*WASM*/',base64.b64encode(open('web/vitxlie.wasm','rb').read()).decode())
open('web/index.html','w').write(h)
P
ls -l web/vitxlie.wasm web/index.html
