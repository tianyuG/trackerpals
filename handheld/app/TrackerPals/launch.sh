#!/bin/sh
# The TrimUI menu runs this when TrackerPals is picked from Apps.
cd "$(dirname "$0")" || exit 1
SD="${SDCARD_PATH:-/mnt/SDCARD}"
mkdir -p data "$SD/Music"
LOG=data/log.txt
# Keep the logs of the last five sessions: log.1.txt is the one before this.
for n in 4 3 2 1; do
    [ -f "data/log.$n.txt" ] && mv -f "data/log.$n.txt" "data/log.$((n + 1)).txt"
done
[ -f "$LOG" ] && mv -f "$LOG" data/log.1.txt

# SDL2 comes from the firmware: only its build knows the TrimUI display.
export LD_LIBRARY_PATH="/usr/trimui/lib:/usr/lib:/lib:$LD_LIBRARY_PATH"

# Play through a Bluetooth headset if one is connected now.
if [ -z "$AUDIODEV" ] && bluealsa-aplay -L 2>/dev/null | grep -q playback; then
    export AUDIODEV=bluealsa
fi

# Keep the firmware's idle timer from putting the device to sleep during music.
# Leave the files alone if the "never sleep" setting already made them.
MADE=""
for f in /tmp/stay_awake /tmp/stay_alive; do
    [ -e "$f" ] || { touch "$f"; MADE="$MADE $f"; }
done
rm -f /tmp/trackerpals-backlight /tmp/trackerpals-power

{
    date
    uname -a
    echo "AUDIODEV=${AUDIODEV:-default}"
    # Which lights this model has, and their settings now. Only reads them.
    for f in "${LED_DIR:-/sys/class/led_anim}"/*; do
        [ -f "$f" ] && echo "light ${f##*/}: $(head -c 200 "$f" 2>/dev/null | tr '\n' ' ')"
    done
} > "$LOG" 2>&1

# Songs are looked for in these folders; add more as extra arguments.
./trackerpals "$SD/Music" "$SD/Media/Music" >> "$LOG" 2>&1
STATUS=$?
echo "exit status $STATUS" >> "$LOG"

# If it crashed with the screen off, turn the light back on.
if [ -f /tmp/trackerpals-backlight ]; then
    ./trackerpals --backlight "$(cat /tmp/trackerpals-backlight)" >> "$LOG" 2>&1
fi
# The same for the CPU and GPU speed limits.
if [ -f /tmp/trackerpals-power ]; then
    while read -r VALUE FILE; do echo "$VALUE" > "$FILE"; done < /tmp/trackerpals-power
    rm -f /tmp/trackerpals-power
fi
[ -n "$MADE" ] && rm -f $MADE
exit "$STATUS"
