#!/usr/bin/env bash
# Sets up trackerpals on Raspberry Pi OS Lite (Bookworm or Trixie, 64-bit).
# Run from the repository folder as your normal user: ./deploy/install.sh
set -euo pipefail

REPO="$(cd "$(dirname "$0")/.." && pwd)"
USER_NAME="$(id -un)"

echo "== Installing system packages"
sudo apt-get update
sudo apt-get install -y \
    python3-venv python3-numpy python3-dev g++ make pkg-config \
    libopenmpt-dev libgme-dev libsidplayfp-dev \
    libportaudio2 libsdl2-2.0-0 fonts-dejavu-core \
    pipewire pipewire-alsa pipewire-pulse wireplumber libspa-0.2-bluetooth bluez

echo "== Building the SID shim"
make -C "$REPO/trackerpals/native"

echo "== Creating the Python environment"
python3 -m venv --system-site-packages "$REPO/.venv"
"$REPO/.venv/bin/pip" install --upgrade pip
"$REPO/.venv/bin/pip" install pygame-ce sounddevice

echo "== Permissions for the screen, touch input, audio and Bluetooth"
sudo usermod -aG video,render,input,audio,bluetooth "$USER_NAME"
# Keep the user session (and so PipeWire) running without anyone logging in.
sudo loginctl enable-linger "$USER_NAME"

echo "== Mounting USB drives automatically (read-only) under /media/usb-<uuid>"
sudo install -m 644 "$REPO/deploy/99-trackerpals-usb.rules" /etc/udev/rules.d/
sudo udevadm control --reload-rules

echo "== Music folder and settings"
mkdir -p "$HOME/Music" "$HOME/.config/trackerpals"
if [ ! -f "$HOME/.config/trackerpals/config.toml" ]; then
    cp "$REPO/deploy/config.example.toml" "$HOME/.config/trackerpals/config.toml"
fi

echo "== Starting on boot"
mkdir -p "$HOME/.config/systemd/user"
sed "s|@REPO@|$REPO|g" "$REPO/deploy/trackerpals.service" > "$HOME/.config/systemd/user/trackerpals.service"
systemctl --user daemon-reload
systemctl --user enable trackerpals.service

echo
echo "Done. Reboot, and trackerpals starts on the screen."
echo "Logs: journalctl --user -u trackerpals -f"
