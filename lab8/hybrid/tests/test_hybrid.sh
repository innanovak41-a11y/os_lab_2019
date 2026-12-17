#!/bin/bash
# Автотесты для гибридной файловой системы (6 тестов)

MNT=/tmp/hybrid_test_$$
CACHE=/tmp/hybrid_cache
DB=/tmp/hybridfs.db
PASS=0
FAIL=0

BIN=./hybridfs

setup() {
    rm -rf $MNT
    rm -f $DB
    rm -rf $CACHE
    mkdir -p $MNT $CACHE
    $BIN $MNT -f -s &
    FUSE_PID=$!
    sleep 1
}

teardown() {
    fusermount3 -uz $MNT 2>/dev/null
    kill $FUSE_PID 2>/dev/null
    wait $FUSE_PID 2>/dev/null
    rm -rf $MNT
    rm -f $DB
}

test_pass() { PASS=$((PASS+1)); echo "  [PASS] $1"; }
test_fail() { FAIL=$((FAIL+1)); echo "  [FAIL] $1"; }

echo "=== Запуск автотестов Hybrid Storage ==="
setup

# T1: Корень существует
stat $MNT > /dev/null 2>&1 && test_pass "T1: root exists" || test_fail "T1: root exists"

# T2: Создание файла
echo "test data" > $MNT/file1.txt
[ -f $MNT/file1.txt ] && test_pass "T2: create file" || test_fail "T2: create file"

# T3: Чтение файла
[ "$(cat $MNT/file1.txt)" = "test data" ] && test_pass "T3: read file" || test_fail "T3: read file"

# T4: Файл в hot tier (локальный кэш)
[ -f $CACHE/file1.txt ] && test_pass "T4: file in hot cache" || test_fail "T4: file in hot cache"

# T5: Запись в файл
echo "modified data" > $MNT/file1.txt
[ "$(cat $MNT/file1.txt)" = "modified data" ] && test_pass "T5: write file" || test_fail "T5: write file"

# T6: Удаление файла
rm $MNT/file1.txt
[ ! -f $MNT/file1.txt ] && test_pass "T6: unlink file" || test_fail "T6: unlink file"

teardown

echo ""
echo "============================="
echo "Results: $PASS passed, $FAIL failed (Total: $((PASS+FAIL)))"
echo "============================="
[ $FAIL -eq 0 ] && exit 0 || exit 1