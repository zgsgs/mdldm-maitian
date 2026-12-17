#!/bin/bash
# 重新生成屏幕字体（只在你改了界面文字、出现缺字时需要）。
# 字体：Noto Sans SC（思源黑体，SIL OFL 1.1），从 https://fonts.google.com/noto/specimen/Noto+Sans+SC 下载可变字体，
# 放到 tools/fonts/NotoSansSC-VF.ttf；需要 Python 的 fonttools 和 Node（npx）。
set -e
cd "$(dirname "$0")"
mkdir -p fonts
python3 - <<'PY'
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
for w in (400, 600):
    instancer.instantiateVariableFont(TTFont('fonts/NotoSansSC-VF.ttf'), {'wght': w}).save(f'fonts/NotoSansSC-{w}.ttf')
PY
# 字符范围沿用现有字体文件第 4 行的 Opts（界面新增文字时，把字加到 sym_full.txt / sym_small.txt 再改这里的范围）
for n in f_cn13 f_cn16 f_cn18b f_num22 f_num30 f_num40; do
  f=../firmware/main/$n.c
  opts=$(sed -n 4p "$f" | sed 's/^ \* Opts: //')
  w=400; case $n in f_cn18b|f_num*) w=600;; esac
  opts=$(echo "$opts" | sed -E "s#--font [^ ]+#--font fonts/NotoSansSC-$w.ttf#; s#-o [^ ]+#-o $f#")
  eval npx -y lv_font_conv@1.5.3 $opts
  echo "ok $n"
done
