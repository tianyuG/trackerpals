#!/bin/sh
# Onion runs this when the app is picked from Apps. MainUI has already exited
# and Onion brings it back when tpbench quits.
cd "$(dirname "$0")"

# Onion's audioserver holds the audio device; stop it the way Onion's own
# music player (GMU) does. Onion restarts it after the app.
if [ -f /mnt/SDCARD/.tmp_update/script/stop_audioserver.sh ]; then
    . /mnt/SDCARD/.tmp_update/script/stop_audioserver.sh
fi

# Keep the device from sleeping during a long benchmark.
touch /tmp/stay_awake

# SDL 1.2 and the SigmaStar MI libraries come from the system.
export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:/mnt/SDCARD/miyoo/lib:/customer/lib:/config/lib:/mnt/SDCARD/.tmp_update/lib:/mnt/SDCARD/.tmp_update/lib/parasyte"

./tpbench > log.txt 2>&1

rm -f /tmp/stay_awake
