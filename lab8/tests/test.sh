#!/bin/bash
# Автотесты для FUSE+SQLite (13 тестов)
MNT=/tmp/mnt_test_$$
DB=/tmp/sqlitefs_test_$$.db
PASS=0
FAIL=0

BIN=../sqlitefs

setup() {
    rm -rf $MNT
    rm -f $DB
    mkdir -p $MNT
    # Передаём путь к БД через переменную окружения (без -o db=)
    SQLITEFS_DB=$DB $BIN $MNT -f -s &
    FUSE_PID=$!
    sleep 1
}

teardown() {
    fusermount3 -uz $MNT 2>/dev/null
    kill $FUSE_PID 2>/dev/null
    wait $FUSE_PID 2>/dev/null
    rm -rf $MNT
    rm -f $DB $DB-wal $DB-shm
}

test_pass() { PASS=$((PASS+1)); echo "  [PASS] $1"; }
test_fail() { FAIL=$((FAIL+1)); echo "  [FAIL] $1"; }

echo "=== Запуск автотестов ==="
setup

# T1: Корень существует
stat $MNT > /dev/null 2>&1 && test_pass "T1: root exists" || test_fail "T1: root exists"

# T2: mkdir создаёт каталог
mkdir $MNT/dir1 && test_pass "T2: mkdir" || test_fail "T2: mkdir"

# T3: rmdir удаляет пустой каталог
rmdir $MNT/dir1 && test_pass "T3: rmdir empty" || test_fail "T3: rmdir empty"

# T4: rmdir непустого каталога даёт ошибку
mkdir $MNT/dir2
touch $MNT/dir2/f.txt
rmdir $MNT/dir2 2>/dev/null
[ $? -ne 0 ] && test_pass "T4: rmdir non-empty fails" || test_fail "T4: rmdir non-empty fails"
rm $MNT/dir2/f.txt
rmdir $MNT/dir2

# T5: create + write + read
printf 'hello' > $MNT/file.txt
[ "$(cat $MNT/file.txt)" = "hello" ] && test_pass "T5: write+read" || test_fail "T5: write+read"

# T6: append (дописывание)
printf ' world' >> $MNT/file.txt
[ "$(cat $MNT/file.txt)" = "hello world" ] && test_pass "T6: append" || test_fail "T6: append"

# T7: unlink (удаление файла)
rm $MNT/file.txt
[ ! -f $MNT/file.txt ] && test_pass "T7: unlink" || test_fail "T7: unlink"

# T8: truncate до нуля
printf 'data' > $MNT/trunc.txt
: > $MNT/trunc.txt
[ "$(stat -c %s $MNT/trunc.txt)" = "0" ] && test_pass "T8: truncate to 0" || test_fail "T8: truncate to 0"
rm $MNT/trunc.txt

# T9: getattr возвращает правильный размер
printf '12345' > $MNT/size.txt
[ "$(stat -c %s $MNT/size.txt)" = "5" ] && test_pass "T9: getattr size" || test_fail "T9: getattr size"
rm $MNT/size.txt

# T10: readdir показывает содержимое
mkdir $MNT/readdir_test
touch $MNT/readdir_test/a $MNT/readdir_test/b
ls $MNT/readdir_test | grep -q "a" && test_pass "T10: readdir" || test_fail "T10: readdir"
rm -rf $MNT/readdir_test

# T11: Дубликат имени даёт ошибку (используем O_EXCL через Python)
touch $MNT/dup
python3 -c "import os; os.open('$MNT/dup', os.O_CREAT|os.O_EXCL|os.O_WRONLY, 0o644)" 2>/dev/null
[ $? -ne 0 ] && test_pass "T11: duplicate name fails" || test_fail "T11: duplicate name fails"
rm -f $MNT/dup

# T12: Чтение несуществующего файла даёт ошибку
cat $MNT/nonexistent.txt 2>/dev/null
[ $? -ne 0 ] && test_pass "T12: read nonexistent fails" || test_fail "T12: read nonexistent fails"

# T13: Сохранность после перезапуска (Persistence)
printf 'persistent_data' > $MNT/persist.txt
fusermount3 -uz $MNT 2>/dev/null
kill $FUSE_PID 2>/dev/null
wait $FUSE_PID 2>/dev/null
sleep 1

mkdir -p $MNT
SQLITEFS_DB=$DB $BIN $MNT -f -s &
FUSE_PID=$!
sleep 1

[ "$(cat $MNT/persist.txt)" = "persistent_data" ] && test_pass "T13: persistence after restart" || test_fail "T13: persistence after restart"
rm $MNT/persist.txt

teardown

echo ""
echo "============================="
echo "Results: $PASS passed, $FAIL failed (Total: $((PASS+FAIL)))"
echo "============================="
[ $FAIL -eq 0 ] && exit 0 || exit 1