#!/bin/sh
# Compiles each public header of a cosmocc alone, as C and as C++.
#
#   tool/cosmocc/check/headers.sh COSMOCC_DIR
#
# The monorepo builds its headers as C23. cosmocc uses C17 and C++17, so a
# header can be good there and bad here.
set -eu

bin=$(cd "$1/bin" && pwd)
inc=$(cd "$1/include" && pwd)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT

# The headers of nsync are only for C.
cat > "$work/one.sh" <<'EOF'
lang=$2 header=$3
case $lang:$header in c++:nsync*) exit 0 ;; esac
case $lang in c) cc=cc ;; *) cc=c++ ;; esac
name=$(echo "$lang.$header" | tr / _)
echo "#include <$header>" > "$name.$lang"
if ! sh "$1/x86_64-unknown-cosmo-$cc" -c -x "$lang" -o "$name.o" "$name.$lang" 2> "$name.log"; then
  echo "FAIL: <$header> does not compile as $lang"
  grep -m 3 error "$name.log"
  exit 1
fi
EOF

(cd "$inc" && ls *.h arpa/*.h net/*.h netinet/*.h sys/*.h |
  grep -v 'intrin\.h$\|^arm_\|^mm3dnow\|^mm_malloc') > "$work/list"
cd "$work"
for lang in c c++; do
  xargs -P "$(nproc)" -n 1 sh one.sh "$bin" "$lang" < list || bad=1
done
echo "$(wc -l < list) headers"
test -z "${bad:-}"
