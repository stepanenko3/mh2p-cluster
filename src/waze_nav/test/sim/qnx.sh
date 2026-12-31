#!/bin/sh
# Runs the car's own waze_nav on QNX 6.5 under QEMU (the unit has 6.6) with a recorded drive on a pretended display.
#   sh qnx.sh RUNS OUT PARTS DRIVE.FAULT...
# RUNS: run.py's OUT folder (runs/ and drives/ of an earlier run or --build). OUT: gets DRIVE.FAULT.out for run.py
# --raw, and .log (waze_nav's) and .serial. PARTS: tests/qemu of luka-dev/qnx65-armv7-toolchain (startup-virt,
# libstartup.a, devc-serdebug). Docker images: qnx65-armv7-toolchain:4.9 and QEMU=waze-qemu:local (Debian with qemu-system-arm).
# /tmp is /dev/shmem here, so --ring=/ring is found with shm_open(), as in the car.
# The clock goes by instructions (-icount), about 5 ns each as measured with a loop, whatever else the computer does:
# good for comparing two versions, no measure of the unit.
# Copyright (c) 2026 the mh2p-cluster contributors. GPL-3.0-or-later.
set -e
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$here/../../.." && pwd)
runs=$(cd "$1" && pwd); mkdir -p "$2"; out=$(cd "$2" && pwd); parts=$(cd "$3" && pwd); shift 3
QEMU=${QEMU:-waze-qemu:local} TOOL=${TOOL:-qnx65-armv7-toolchain:4.9}
bin=${BIN:-$src/../modkit/Mods/ClusterIntegration/Update/waze_nav/waze_nav}
w=$(mktemp -d "$HOME/.waze-qnx.XXXXXX"); trap 'rm -rf "$w"' EXIT INT TERM
cp "$parts/startup-virt" "$parts/libstartup.a" "$parts/devc-serdebug" "$bin" "$w/"
docker run --rm --platform linux/amd64 --network none -v "$src":/s:ro -v "$w":/w "$TOOL" sh -ec '
P=arm-unknown-nto-qnx6.5.0eabi-gcc; F="-std=gnu99 -O2 -Wall"; cd /s/waze_nav
$P $F test/sim/player.c test/sim/play.c wn_shot.c wn_reader.c -o /w/player -lm
$P $F -fPIC -shared -Wl,-soname,libscreen.so.1 test/sim/fake_screen.c test/sim/play.c wn_shot.c wn_reader.c -o /w/libscreen.so.1 -lm
T=/opt/qnx650/target/qnx6/armle-v7; cp $T/lib/libc.so.3 $T/lib/libm.so.2 $T/boot/sys/procnto-smp $T/bin/cat $T/bin/slay /w/'
for d; do
        m=$w/$d; mkdir -p "$m"
        # the pictures this drive names, under short names
        awk -v m="$m" '$2 == "frame" { n = $3; if (!(n in s)) { s[n] = ++k ".wns"; print n, s[n] > (m "/map") } $3 = s[n] } $2 != "crash" { print }' "$runs/runs/$d/timeline.txt" > "$m/timeline.txt"
        secs=$(awk '{ t = $1 } END { print int(t / 1000) + 25 }' "$m/timeline.txt")
        {
        cat <<EOF
[linker="(40;1;)qcc -bootstrap -nostdlib -Wl,--no-keep-memory -Vgcc_ntoarmv7%(m!=3,%(m!=6,%(e==0, -EL%)%(e==1, -EB%)%)%)%(h!=0, -Wl,-Ttext -Wl,0x%t%)%(d!=0, -Wl,-Tdata -Wl,0x%d%) -o%o %i %[M -L%^i -Wl,-uinit_%n -lmod_%n%] /w/libstartup.a -L/opt/qnx650/target/qnx6/armle-v7/lib -L/opt/qnx650/target/qnx6/armle-v7/usr/lib -llzo -lucl -ldrvr"]
[linker="(40;2;)cp %i %o"]
[image=0x40200000]
[virtual=armle-v7,raw] .bootstrap = {
    startup-virt -v -S
    PATH=:/proc/boot LD_LIBRARY_PATH=:/proc/boot procnto-smp
}
[+script] .script = {
    procmgr_symlink ../../proc/boot/libc.so.3 /usr/lib/ldqnx.so.2
    devc-serdebug -e -F -S
    waitfor /dev/ser1 4
    reopen /dev/ser1
    SYSNAME=nto
    PATH=/proc/boot
    LD_LIBRARY_PATH=/proc/boot
    PLAY_FOLDER=/d
    PLAY_WORK=/tmp
    waze_nav --mode=show --state=/tmp/cluster_cp.state --session=/tmp/session --video=/tmp/video --ring=/ring --log=/tmp/log --seconds=$secs &
    player /d /tmp
    slay -s TERM waze_nav
    waitfor /dev/none 1
    display_msg "@@LOG"
    cat /tmp/log
    display_msg "@@DONE"
}
[type=link] /usr/lib/ldqnx.so.2=/proc/boot/libc.so.3
[type=link] /dev/console=/dev/ser1
[type=link] /tmp=/dev/shmem
[perms=+r,+x]
EOF
        for f in libc.so.3 libm.so.2 libscreen.so.1 procnto-smp devc-serdebug waze_nav player cat slay; do echo "$f=/w/$f"; done
        echo "/d/timeline.txt=/w/$d/timeline.txt"
        while read n s; do cp "$runs/runs/$d/$n" "$m/$s" 2>/dev/null || cp "$runs/${n#../../}" "$m/$s"; echo "/d/$s=/w/$d/$s"; done < "$m/map"
        awk '$2 == "state" { print $3 }' "$m/timeline.txt" | sort -u | while read n; do mkdir -p "$m/states"; cp "$runs/runs/$d/$n" "$m/$n"; echo "/d/$n=/w/$d/$n"; done
        } > "$m/ifs.build"
done
docker run --rm --platform linux/amd64 --network none -v "$w":/w -w /w "$TOOL" sh -c '
T=/opt/qnx650/target/qnx6/armle-v7; mkdir /q; cat > /q/qcc <<"X"
#!/bin/sh
# the image has no qcc: GCC with what qcc -bootstrap adds
for a; do shift; case $a in -bootstrap|-V*|-EL) ;; *) set -- "$@" "$a" ;; esac; done
exec arm-unknown-nto-qnx6.5.0eabi-gcc -static "$@" -lgcc
X
chmod 755 /q/qcc; export PATH=/q:$PATH MKIFS_PATH=/w:$T/boot/sys:$T/bin:$T/sbin:$T/usr/sbin:$T/lib:$T/usr/lib
for d; do (mkifs $d/ifs.build $d/ifs.bin > $d/mkifs.log 2>&1 || { echo "mkifs $d:"; tail -5 $d/mkifs.log; }) & done; wait' - "$@"
for d; do
        docker run --rm --name "waze-qnx-$$-$d" --network none -v "$w/$d":/i:ro "$QEMU" timeout ${LIMIT:-170} qemu-system-arm -M virt -m 1024 -cpu cortex-a15 -accel tcg,thread=single -icount shift=${SHIFT:-0},sleep=off \
                -device loader,file=/i/ifs.bin,addr=0x40200000,force-raw=on -device loader,addr=0x40200000,cpu-num=0 -display none -serial stdio -monitor none -nic none < /dev/null 2>&1 |
                { awk '{ sub(/\r$/, ""); print; fflush() } /@@DONE/ { exit }' > "$out/$d.serial"; docker kill "waze-qnx-$$-$d" > /dev/null 2>&1 || true; } &
done
wait
rc=0
for d; do
        awk '/^@[SE] /' "$out/$d.serial" > "$out/$d.out"
        awk '/@@DONE/ { p = 0 } p { print } /@@LOG/ { p = 1 }' "$out/$d.serial" > "$out/$d.log"
        if grep '^@E' "$out/$d.out" > /dev/null; then echo "$d: played in QNX"; else echo "$d: did not end, see $out/$d.serial"; tail -8 "$out/$d.serial"; rc=1; fi
done
exit $rc
