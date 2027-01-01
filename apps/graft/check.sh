#!/bin/sh
# Everything `release` does for a program that has nothing to do with actors: a small web server that is called all the time while
# it is changed for others. Nobody may be turned away.   sh apps/graft/check.sh
set -eu; cd "$(dirname "$0")/../.."; R=$PWD; D=$(mktemp -d); P=""
trap 'touch "$D/stop"; kill -9 $P 2>/dev/null; rm -r "$D"' EXIT
blood build graftctl.main --release --export-rt -o "$D/graft" > "$D/log" 2>&1 || { cat "$D/log"; exit 1; }
mkdir -p "$D/std" "$D/pkg" "$D/shop"; cp -r std/. "$D/std/"; cp -r pkg/graft "$D/pkg/"; find "$D/std" "$D/pkg" -name '*_tests.blood' -delete
cd "$D"; A="$D/graft"
echo 'Workspace { members: ["std", "pkg/*", "shop"] }' > workspace.blood
echo 'Package { name: "shop", deps: [Dep { name: "graft" }] }' > shop/package.blood
bad() { echo "FAILED: $1"; [ -f said ] && cat said; [ -f run.log ] && head -20 run.log; exit 1; }
expect() { grep -q "$1" said || bad "expected: $1"; }
refuse() { if timeout 600 "$@" > said 2>&1; then bad "$* should not work"; fi; }
make() { # an edit of the first shop, as release $1
  sed -e "$2" "$R/apps/graft/live/shop.txt" > shop/main.blood; $A build shop > said 2>&1 || bad "release $1"; }
make 1 ''; cp -r shop/history h1
again() { rm -r shop/history; cp -r h1 shop/history; make "$1" "$2"; mv releases/shop-2.so "releases/$1.so"; }
# Release 2 has new prices, and the words of release 1.
again good 's/item \* 3u64/item * 4u64/; s/one: /two: /'; expect "new code: Prices$"; expect "as before: Words$"; expect "to follow release 1"
[ "$(ls releases | grep -c "^Words-")" = 1 ] && [ "$(ls releases | grep -c "^Prices-")" = 2 ] || bad "each part has a library of its own"
again crash 's/{ item \* 3u64 }/{ let none: Vec<u64> = []; none[item] }/'
again whole 's/^    graft.serve/    let none: Vec<u64> = []; let _ = none[2]\n&/'
again ends 's/^    graft.serve.*/    if !graft.leaving(seat) { return () }/'

$A run releases/shop-1.so --port 7960 > run.log 2>&1 & P=$!; sleep 1
calls() { rm -f stop; python3 "$R/apps/graft/live/callers.py" > calls 2>&1 & C=$!; sleep 1; }
hung_up() { touch stop; wait $C; cat calls; awk '/failed|nothing/{n+=$1} END{print n+0}' calls; }
calls
echo "a good release takes over, and back"; $A upgrade releases/good.so --trial 1 > said || bad upgrade; expect "release 2 has taken over"; sleep 1; $A status > said; expect "release 2 in charge"
$A rollback > said || bad rollback; sleep 1; $A status > said; expect "release 1 in charge"
for i in 1 2 3; do $A upgrade releases/good.so --trial 0 > said || bad upgrade; $A rollback > said || bad rollback; done
hung_up > said; grep -q "one: that is 21 pounds" said && grep -q "two: that is 28 pounds" said || bad "both should have answered"
[ "$(tail -1 said)" = 0 ] || bad "somebody was turned away"; cat calls; calls
echo "one that crashes is taken back"; refuse $A upgrade releases/crash.so --trial 5; expect "taken back: it crashed"
echo "one that crashes as a whole is taken back"; refuse $A upgrade releases/whole.so --trial 5; expect "taken back: it crashed as a whole"
echo "one that ends is taken back"; refuse $A upgrade releases/ends.so --trial 5; expect "taken back: it came to its end"
# Only those whom the bad ones crashed on have heard nothing: at most as many as it answers at a time, for each of the two.
sleep 1; hung_up > said; [ "$(tail -1 said)" -le 32 ] || bad "somebody was turned away"; cat calls
kill -9 $P; wait $P 2>/dev/null || true
echo "it starts again with what was in charge last"
$A run --port 7960 > run.log 2>&1 & P=$!; sleep 1; $A status > said; expect "release 1 in charge"
# Release 2 was taken back above, so what is built now goes on from 1.
cp -r shop/history h2; make 3 's/one: /three: /'; expect "release 3, to follow release 1"; rm -r h2
$A upgrade shop-3 > said 2>&1 && bad "there is no such file"; $A upgrade releases/shop-3.so --trial 0 > said || bad "release 3 from 1"
kill -9 $P; wait $P 2>/dev/null || true
refuse $A run releases/shop-1.so --port 7960; expect "was in charge here last"
$A run --port 7960 > run.log 2>&1 & P=$!; sleep 1; $A status > said; expect "release 3 in charge"
touch releases/Words-0123456789.so releases/mine.so; $A clean > said; expect "Words-0123456789"; [ -f releases/mine.so ] && [ -f releases/shop-1.so ] && [ -f releases/shop-3.so ] || bad "clean took too much"
kill -9 $P; wait $P 2>/dev/null || true
$A run --port 7960 > run.log 2>&1 & P=$!; sleep 1; $A status > said; expect "release 3 in charge"; kill -9 $P; wait $P 2>/dev/null || true; P=""
echo "a fix goes forward from one that crashes, and from one that has crashed as a whole"
for w in crash whole; do rm -rf shop/history .graft/last; cp -r h1 shop/history
  case $w in crash) E='s/{ item \* 3u64 }/{ let none: Vec<u64> = []; none[item] }/';; *) E='s/^    graft.serve/    let none: Vec<u64> = []; let _ = none[2]\n&/';; esac
  make 2 "$E"; $A run releases/shop-2.so --port 7960 > run.log 2>&1 & P=$!; sleep 1.5; make 3 's/one: /fixed: /'; expect "to follow release 2"
  [ $w = whole ] || { calls; sleep 1; }; $A upgrade releases/shop-3.so --trial 1 > said || bad "the fix after $w"; [ $w = whole ] || hung_up > /dev/null
  curl -s --noproxy localhost localhost:8088/ > said || bad "nobody answers after $w"; expect "fixed: "; kill -9 $P; wait $P 2>/dev/null || true; done; P=""
echo "with a key, only what is signed runs"; $A key > said || bad key; expect "keep it safe"; refuse $A key; expect "not replaced"
refuse $A run --port 7960; expect "is not signed"
rm .graft/last; again signed 's/one: /signed: /'; mv releases/shop-2.so.sig releases/signed.so.sig; rm -r shop/history; mv releases/shop-1.so old.so; make 1 ''; [ -f releases/shop-1.so.sig ] || bad "release 1 has a signature"
$A run releases/shop-1.so --port 7960 > run.log 2>&1 & P=$!; sleep 1
cp releases/signed.so releases/bent.so; cp releases/signed.so.sig releases/bent.so.sig; printf x | dd of=releases/bent.so bs=1 seek=300000 conv=notrunc 2> /dev/null
refuse $A upgrade releases/bent.so; expect "was not signed with the key"
refuse $A upgrade releases/good.so; expect "is not signed"
mv .graft/key key; refuse $A build shop; expect "is needed to make one"
mv graft.pub pub; $A key > said; mv .graft/key other; mv key .graft/key; refuse $A build shop; expect "do not belong together"
echo "graft: ok"
