#!/bin/sh
# Onion runs this when TrackerPals is picked from Apps. MainUI has already
# exited and Onion brings it back when trackerpals quits.
cd "$(dirname "$0")"

# Onion's audioserver holds the audio device; stop it the way Onion's own
# music player (GMU) does. Onion restarts it after the app.
if [ -f /mnt/SDCARD/.tmp_update/script/stop_audioserver.sh ]; then
    . /mnt/SDCARD/.tmp_update/script/stop_audioserver.sh
fi

# Keep Onion from suspending the device while music plays with the screen off.
touch /tmp/stay_awake

# SDL 1.2 and the SigmaStar MI libraries come from the system. ./lib holds
# fallback copies of SDL_ttf and FreeType, used only if the system has none.
export LD_LIBRARY_PATH="$LD_LIBRARY_PATH:/mnt/SDCARD/miyoo/lib:/customer/lib:/config/lib:/mnt/SDCARD/.tmp_update/lib:/mnt/SDCARD/.tmp_update/lib/parasyte:$(pwd)/lib"

# Songs are looked for in these folders; add more as extra arguments.
mkdir -p data
./trackerpals /mnt/SDCARD/Media/Music /mnt/SDCARD/Music > data/log.txt 2>&1

rm -f /tmp/stay_awake
