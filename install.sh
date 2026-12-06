#!/usr/bin/env bash
set -Eeuo pipefail
camera_only=0
persist=0
for arg in "$@"; do
    case "$arg" in
        --camera-only) camera_only=1 ;;
        --persist-camera) persist=1 ;;
        -h|--help)
            printf '%s\n' 'Usage: bash install.sh [--camera-only] [--persist-camera]' \
                'Default: install desktop app, build dependencies and virtual webcam.' \
                '--camera-only: install/configure only the virtual webcam.' \
                '--persist-camera: recreate the virtual webcam at boot using systemd.'
            exit 0 ;;
        *) printf 'Unknown option: %s\n' "$arg" >&2; exit 1 ;;
    esac
done
die(){ printf 'CamRelay: %s\n' "$*" >&2; exit 1; }
log(){ printf '\n==> %s\n' "$*"; }
[[ $EUID -ne 0 ]] || die 'Run as your regular desktop user, not root. sudo is invoked only as needed.'
command -v pacman >/dev/null || die 'This installer supports Arch-based distributions with pacman.'
command -v sudo >/dev/null || die 'sudo is required.'
kernel="$(uname -r)"
pkgbase_file="/usr/lib/modules/$kernel/pkgbase"
[[ -r "$pkgbase_file" ]] || die "Running kernel $kernel has no installed module metadata. Reboot into the installed kernel and retry."
read -r pkgbase < "$pkgbase_file"
[[ "$pkgbase" =~ ^[a-zA-Z0-9@._+-]+$ ]] || die 'Cannot safely identify the running kernel package.'
headers="$pkgbase-headers"
log "Running kernel: $kernel; headers package: $headers"
# A newly installed kernel/header pair may not match the currently booted kernel.
# Detect that before installing anything or invoking DKMS.
if [[ ! -d "/usr/lib/modules/$kernel/build" ]] && pacman -Q "$headers" >/dev/null 2>&1; then
    printf 'Installed headers: %s\n' "$(pacman -Q "$headers")" >&2
    printf 'Running kernel: %s\n' "$kernel" >&2
    die 'Installed headers do not match the running kernel. Reboot into the installed kernel and retry.'
fi
if ! pacman -Si "$headers" >/dev/null 2>&1 && ! pacman -Q "$headers" >/dev/null 2>&1; then
    die "Cannot find $headers in configured repositories. Install matching headers for this kernel first."
fi
packages=("$headers" dkms v4l2loopback-dkms v4l2loopback-utils v4l-utils)
if (( ! camera_only )); then
    packages+=(base-devel cmake ninja git qt6-base qt6-multimedia openssl)
fi
# --needed alone still upgrades installed targets when newer versions exist.
# Only request missing packages; do not request upgrades to installed libraries.
missing=()
for package in "${packages[@]}"; do
    if ! pacman -Q "$package" >/dev/null 2>&1; then missing+=("$package"); fi
done
if (( ${#missing[@]} )); then
    log 'Installing missing dependencies (review the pacman transaction before approving)'
    printf 'Missing: %s\n' "${missing[*]}"
    printf '%s\n' 'No package database refresh or full system upgrade is performed.' \
        'Arch does not support partial upgrades. If dependencies conflict, stop and perform a normal system update.'
    if ! sudo pacman -S --needed "${missing[@]}"; then
        die 'Dependency installation failed. Do not force dependencies or replace OpenSSL manually. Update the system using your distribution-supported full upgrade procedure, reboot if necessary, and retry.'
    fi
else
    log 'All required packages are already installed; skipping pacman'
fi
# Missing headers could have been installed for a newer repository kernel.
[[ -d "/usr/lib/modules/$kernel/build" ]] || die "Headers do not match $kernel. Reboot into the installed kernel and retry."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT

if (( ! camera_only )); then
    log 'Building CamRelay from a fresh checkout (your existing clone is not modified)'
    git clone --depth 1 --branch main https://github.com/Anshul-sys32/CamRelay.git "$tmp/source"
    git -C "$tmp/source" rev-parse --short HEAD
    jobs="$(nproc)"
    if (( jobs > 4 )); then jobs=4; fi
    cmake -S "$tmp/source" -B "$tmp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build "$tmp/build" --parallel "$jobs"
    ctest --test-dir "$tmp/build" --output-on-failure
    log 'Installing desktop app and launcher for the current user'
    data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
    bin="$HOME/.local/bin"
    # Refuse unusual paths rather than produce an incorrectly escaped Desktop Entry.
    [[ "$bin" =~ ^/[a-zA-Z0-9_./\ -]+$ ]] || die 'Unsupported home path for desktop launcher.'
    mkdir -p "$bin" "$data_home/applications" "$data_home/icons/hicolor/scalable/apps" "$data_home/doc/camrelay"
    install -m755 "$tmp/build/camrelay" "$bin/camrelay"
    install -m644 "$tmp/source/packaging/linux/camrelay.svg" "$data_home/icons/hicolor/scalable/apps/camrelay.svg"
    install -m644 "$tmp/source/LICENSE" "$data_home/doc/camrelay/LICENSE"
    install -m644 "$tmp/source/README.md" "$data_home/doc/camrelay/README.md"
    sed "s|^Exec=camrelay$|Exec=\"$bin/camrelay\"|" "$tmp/source/packaging/linux/camrelay.desktop" > "$tmp/camrelay.desktop"
    install -m644 "$tmp/camrelay.desktop" "$data_home/applications/camrelay.desktop"
    printf 'Installed: %s/camrelay\n' "$bin"
fi

log 'Checking the module for the running kernel'
[[ -d "/usr/lib/modules/$kernel/build" ]] || die "Headers do not match $kernel. Reboot into the installed kernel and rerun with --camera-only."
if ! modinfo -k "$kernel" v4l2loopback >/dev/null 2>&1; then
    sudo dkms autoinstall -k "$kernel"
fi
modinfo -k "$kernel" v4l2loopback >/dev/null 2>&1 || die "v4l2loopback not built for $kernel. Check dkms status and reboot if the kernel was updated."

# This helper never unloads the module or removes/reconfigures an existing device.
cat > "$tmp/camera-setup" <<'HELPER'
#!/usr/bin/env bash
set -euo pipefail
export PATH=/usr/local/sbin:/usr/local/bin:/usr/bin:/usr/sbin
find_camrelay(){
    local entry device
    for entry in /sys/class/video4linux/video*; do
        [[ -r "$entry/name" ]] || continue
        [[ "$(cat "$entry/name")" == CamRelay ]] || continue
        device="/dev/${entry##*/}"
        [[ -c "$device" ]] || continue
        if v4l2-ctl -d "$device" -D 2>/dev/null | grep -Eq 'Driver name[[:space:]]*:[[:space:]]*v4l2 loopback([[:space:]]|$)'; then
            printf '%s\n' "$device"; return 0
        fi
    done
    return 1
}
if [[ ! -d /sys/module/v4l2loopback ]]; then
    modprobe v4l2loopback devices=0
fi
udevadm settle
if find_camrelay; then exit 0; fi
for n in $(seq 10 63); do
    [[ ! -e "/dev/video$n" && ! -e "/sys/class/video4linux/video$n" ]] || continue
    if v4l2loopback-ctl add -n CamRelay -x 1 "/dev/video$n" >&2; then
        udevadm settle
        find_camrelay && exit 0
        printf 'New webcam could not be verified.\n' >&2; exit 1
    fi
    printf 'Could not create /dev/video%s; checking next free device.\n' "$n" >&2
done
printf 'No usable virtual webcam could be created. Inspect v4l2loopback and kernel logs.\n' >&2
exit 1
HELPER
log 'Creating or reusing the CamRelay system webcam'
device="$(sudo bash "$tmp/camera-setup")"
[[ "$device" =~ ^/dev/video[0-9]+$ && -c "$device" ]] || die 'Virtual webcam device verification failed.'
printf 'Virtual webcam: %s\n' "$device"

if (( persist )); then
    command -v systemctl >/dev/null || die 'Persistent setup requires systemd.'
    cat > "$tmp/camrelay-camera.service" <<'UNIT'
[Unit]
Description=Create CamRelay virtual webcam
After=systemd-modules-load.service

[Service]
Type=oneshot
ExecStart=/usr/local/libexec/camrelay-camera-setup
RemainAfterExit=yes

[Install]
WantedBy=multi-user.target
UNIT
    helper=/usr/local/libexec/camrelay-camera-setup
    unit=/etc/systemd/system/camrelay-camera.service
    for dest in "$helper" "$unit"; do
        src="$tmp/camera-setup"
        if [[ "$dest" == "$unit" ]]; then src="$tmp/camrelay-camera.service"; fi
        if sudo test -e "$dest" || sudo test -L "$dest"; then
            sudo cmp -s "$src" "$dest" || die "Existing $dest differs; inspect it manually before enabling persistence."
        fi
    done
    log 'Enabling requested boot-time webcam provisioning (does not launch or capture media)'
    sudo install -d -m755 /usr/local/libexec
    sudo install -m755 "$tmp/camera-setup" "$helper"
    sudo install -m644 "$tmp/camrelay-camera.service" "$unit"
    sudo systemctl daemon-reload
    sudo systemctl enable camrelay-camera.service
fi

if [[ ! -r "$device" || ! -w "$device" ]]; then
    printf '\nWARNING: Your current login cannot read/write %s.\n' "$device" >&2
    printf '%s\n' 'Check device ACL and active desktop session. If necessary, explicitly join the video group:' >&2
    printf '  sudo usermod -aG video %q\n' "$USER" >&2
    printf '%s\n' 'Then log out and back in. No group membership was changed automatically.' >&2
fi
log 'Installation complete'
printf '%s\n' 'Open CamRelay from the application menu, or run ~/.local/bin/camrelay.'
printf '%s\n' 'Create/use the local certificate, then open Media devices and confirm the detected webcam.'
printf 'If needed, select %s manually before starting the listener.\n' "$device"
printf '%s\n' 'Enable camera on Android, connect, and refresh the browser camera list while streaming.'
if (( ! persist )); then
    printf '%s\n' 'The webcam is temporary across reboot; rerun with --camera-only --persist-camera for boot-time provisioning.'
fi
printf '%s\n' 'No firewall rules, autostart capture, audio-server replacements, or Android SDK were installed.'
