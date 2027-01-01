#!/bin/sh
# Checks which speeds the player asks for, against a made-up /sys. Needs the
# desktop build and a display with OpenGL ES (xvfb-run).
#   xvfb-run -s "-screen 0 1024x768x24" sh handheld/tests/test_power.sh
set -eu
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CPU=$T/sys/devices/system/cpu/cpu0/cpufreq; GPU=$T/sys/class/devfreq/1800000.gpu
mkdir -p "$CPU" "$GPU" "$T/Music" "$T/log"
echo 408000 > "$CPU/scaling_min_freq"; echo 1800000 > "$CPU/scaling_max_freq"; echo ondemand > "$CPU/scaling_governor"
echo "408000 816000 1200000 1608000 1800000 2000000" > "$CPU/scaling_available_frequencies"; echo 408000 > "$CPU/scaling_cur_freq"
echo 2000000 > "$CPU/cpuinfo_max_freq"
echo 200000000 > "$GPU/min_freq"; echo 600000000 > "$GPU/max_freq"; echo "200000000 600000000" > "$GPU/available_frequencies"
echo 200000000 > "$GPU/cur_freq"
mkdir -p "$T/sys/class/thermal/thermal_zone0"; echo 61000 > "$T/sys/class/thermal/thermal_zone0/temp"
python3 -c "import sys; sys.path[:0] = ['tools', '../tests']
from pathlib import Path
from screenshots import demo_mod
demo_mod(Path('$T/Music/a.mod'), 'power', 1)"
run() {  # keys: prints the highest CPU and GPU floor seen, then what is left after quitting
    TP_SYSFS=$T/sys TP_DATA=$T/data TP_FONTS=app/TrackerPals/fonts TP_SHADERS=app/TrackerPals/shaders SDL_AUDIODRIVER=dummy \
        SDL_RENDER_DRIVER=opengles2 TP_SCREENSHOT=$T/s.bmp TP_KEYS=$1 TP_FRAMES=${FRAMES:-30} build/trackerpals-desktop "$T/Music" 2> "$T/log/err" &
    PID=$!; C=0; G=0
    while kill -0 $PID 2>/dev/null; do
        c=$(cat "$CPU/scaling_min_freq"); g=$(cat "$GPU/min_freq")
        # A read during a write can mix the old and new digits: only count real speeds.
        case " $(cat "$CPU/scaling_available_frequencies") " in *" $c "*) [ "$c" -gt $C ] && C=$c ;; esac
        case " $(cat "$GPU/available_frequencies") " in *" $g "*) [ "$g" -gt $G ] && G=$g ;; esac
        sleep 0.02
    done
    wait $PID || { cat "$T/log/err"; exit 1; }
    echo "$C $G $(cat "$CPU/scaling_min_freq") $(cat "$GPU/min_freq")"
}
check() { [ "$2" = "$3" ] && echo "ok   $1" || { echo "FAIL $1: got $2, wanted $3"; cat "$T/log/err"; exit 1; }; }
check "Now Playing asks for some CPU" "$(run A)" "1200000 200000000 408000 200000000"
check "the visualizer asks for everything" "$(run A,Y,A)" "2000000 600000000 408000 200000000"
check "leaving the visualizer gives it back" "$(run A,Y,A,B)" "2000000 600000000 408000 200000000"
check "the highest speed is back too" "$(cat "$CPU/scaling_max_freq")" 1800000
# Something else, such as the firmware's performance mode, sets its own limits.
(for i in $(seq 200); do
    [ "$(cat "$CPU/scaling_min_freq")" = 2000000 ] && { echo 408000 > "$CPU/scaling_min_freq"; echo 1608000 > "$CPU/scaling_max_freq"; break; }
    sleep 0.05
done) &
FRAMES=150 run A,Y,A > /dev/null
check "limits that were changed are set again" "$(grep -c "limits were changed to 408000 to 1608000; set again" "$T/log/err")" 1
[ ! -e /tmp/trackerpals-power ] || { echo "FAIL restore file left behind"; exit 1; }
