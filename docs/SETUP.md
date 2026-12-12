# Setting up trackerpals on a Raspberry Pi

This takes a Raspberry Pi 4 Model B from a blank SD card to trackerpals
starting on its touch screen at boot.

## What you need

- Raspberry Pi 4 Model B, power supply, and a microSD card (16 GB or more)
- A touch screen: the Pimoroni HyperPixel 4.0 (rectangular, touch) or a
  screen on the Pi's DSI display connector, such as the Raspberry Pi Touch Display 2
- Sound: the headphone jack, a USB DAC, an I2S DAC HAT (DSI screens only,
  as the HyperPixel uses the GPIO pins), or a Bluetooth speaker
- Optional: a USB Bluetooth dongle, if Bluetooth audio stutters while other
  Bluetooth devices are in use

## 1. Install Raspberry Pi OS Lite

1. In Raspberry Pi Imager, choose **Raspberry Pi OS Lite (64-bit)**.
2. In its settings, set a user name and password, Wi-Fi, and turn on SSH.
3. Write the card, put it in the Pi, and boot. Then connect over SSH:
   `ssh <user>@<hostname>.local`

## 2. Connect the screen

**HyperPixel 4.0:** with the Pi off, fit the board on the GPIO header. Then
edit the boot config:

```
sudo nano /boot/firmware/config.txt
```

Add this line under `[all]`:

```
dtoverlay=vc4-kms-dpi-hyperpixel4
```

Make sure I2C and SPI are **off** (`sudo raspi-config` → Interface Options),
because the HyperPixel uses those pins. Reboot.

**DSI screen:** connect the ribbon cable to the Pi's DSI connector with the
Pi off. Recent Raspberry Pi OS detects the official displays without config
changes. Follow the screen maker's instructions if it needs an overlay.

## 3. Install trackerpals

```
sudo apt install -y git
git clone https://github.com/tianyuG/trackerpals ~/trackerpals
cd ~/trackerpals
./deploy/install.sh
```

The installer:

- installs libopenmpt, libsidplayfp, Game_Music_Emu, PipeWire, Bluetooth audio support and fonts
- builds the small SID library in `trackerpals/native`
- creates a Python environment in `.venv` with pygame-ce and sounddevice
- adds your user to the video, render, input, audio and bluetooth groups
- mounts USB drives read-only under `/media/usb-<id>` when plugged in
- creates `~/Music` and `~/.config/trackerpals/config.toml`
- starts trackerpals at boot as a systemd user service

## 4. Choose the screen orientation

Open the settings file:

```
nano ~/.config/trackerpals/config.toml
```

| Screen | Setting |
| --- | --- |
| HyperPixel 4.0, landscape | `rotate = 90` (or `270` for the other way up) |
| Landscape DSI screen | `rotate = 0` |

## 5. Check the hardware (Phase 0)

Before relying on the app, run the checks in
[bringup/README.md](../bringup/README.md):

```
systemctl --user stop trackerpals          # free the screen while testing
SDL_VIDEODRIVER=kmsdrm .venv/bin/python bringup/check_display.py --rotate 90
./bringup/check_audio.sh
```

The display check shows where your touches land. The audio check plays a
test tone through each engine.

## 6. Add music

- Copy files into `~/Music`, keeping whatever folder layout you like (for
  example with `scp -r MyMods <user>@<hostname>.local:Music/`).
- Or plug in a USB drive. It appears under **Home** within a few seconds.

The library is indexed in the background. To index everything up front and
see counts:

```
.venv/bin/python -m trackerpals scan
```

## 7. Start it

```
sudo reboot
```

trackerpals starts on the screen after boot. Useful commands:

| Command | What it does |
| --- | --- |
| `systemctl --user restart trackerpals` | Restart the app |
| `systemctl --user stop trackerpals` | Stop it (to use the screen for something else) |
| `journalctl --user -u trackerpals -f` | Follow its log |
| `.venv/bin/python -m trackerpals formats` | List the file types each engine plays |
| `.venv/bin/python -m trackerpals play FILE` | Play a file in the terminal |

## Bluetooth speaker

Pair once from a terminal:

```
bluetoothctl
  power on
  scan on                      # wait until the speaker is listed
  pair XX:XX:XX:XX:XX:XX
  trust XX:XX:XX:XX:XX:XX
  connect XX:XX:XX:XX:XX:XX
  quit
```

PipeWire then uses the speaker. `wpctl status` lists outputs, and
`wpctl set-default <id>` picks one. Bluetooth adds a delay of a few hundred
milliseconds: if the patterns run ahead of the sound, set
`visual_delay_ms = 200` (or whatever lines up) in the config.

## Settings

All settings are optional. See
[deploy/config.example.toml](../deploy/config.example.toml) for the full list
with defaults. The most useful:

| Setting | Default | Meaning |
| --- | --- | --- |
| `roots` | `["~/Music"]` | Folders shown under Home, besides USB drives |
| `rotate` | `0` | Picture rotation for sideways panels |
| `default_song_seconds` | `180` | Length for files that don't state one (most SID and many console rips) |
| `play_count_seconds` | `30` | How long before a track counts as played |
| `visual_delay_ms` | `0` | Extra delay for the visuals, for Bluetooth |
| `songlengths` | none | Path to HVSC `Songlengths.md5` for exact SID lengths |
| `sid_rom_dir` | none | Folder with C64 ROMs `kernal`, `basic`, `chargen` (some RSID tunes need them) |
| `audio_device` | system default | Output name from `python -m sounddevice` |

## Updating

```
cd ~/trackerpals
git pull
make -C trackerpals/native
systemctl --user restart trackerpals
```

## Troubleshooting

| Problem | Try |
| --- | --- |
| Screen stays black, log says the video driver is unavailable | pygame-ce's bundled SDL may lack KMS support: `sudo apt install libsdl2-dev` then `.venv/bin/pip install --force-reinstall --no-binary pygame-ce pygame-ce` |
| HyperPixel blank, `GPIO not allocated` errors | Turn I2C and SPI off, and remove any old HyperPixel driver services |
| Touches land in the wrong place | Try the other `rotate` value; if still off, add `touchscreen-swapped-x-y`, `touchscreen-inverted-x` or `touchscreen-inverted-y` to the overlay line |
| No sound | `wpctl status` to check the default output; `./bringup/check_audio.sh` |
| "No audio output" message in the app | PipeWire wasn't running when the app started: `systemctl --user restart pipewire wireplumber trackerpals` |
| A file type doesn't appear in the browser | `.venv/bin/python -m trackerpals formats` shows what is supported |
| SID tunes cut off or run too long | Point `songlengths` at HVSC's `Songlengths.md5` |
