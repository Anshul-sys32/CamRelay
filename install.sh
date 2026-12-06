#!/usr/bin/env bash
set -Eeuo pipefail
camera_only=0
desktop_only=0
persist=0
check_only=0
for arg in "$@"; do
    case "$arg" in
        --camera-only) camera_only=1 ;;
        --desktop-only) desktop_only=1 ;;
        --check) check_only=1 ;;
        --persist-camera) persist=1 ;;
        -h|--help)
            printf '%s\n' 'Usage: bash install.sh [--camera-only | --desktop-only] [--persist-camera] [--check]' \
                'Default: install desktop app, build dependencies and virtual webcam.' \
                '--camera-only: install/configure only the virtual webcam.' \
                '--desktop-only: install app without a kernel module or virtual webcam.' \
                '--check: report detected kernel, module and package plan without modifying anything.' \
                '--persist-camera: recreate the virtual webcam at boot using systemd.'
            exit 0 ;;
        *) printf 'Unknown option: %s\n' "$arg" >&2; exit 1 ;;
    esac
done
die(){ printf 'CamRelay: %s\n' "$*" >&2; exit 1; }
log(){ printf '\n==> %s\n' "$*"; }
(( !(camera_only && desktop_only) )) || die 'Choose either --camera-only or --desktop-only.'
(( !(desktop_only && persist) )) || die '--persist-camera requires webcam setup.'
[[ "$(uname -s)" == Linux ]] || die 'This installer is for Linux.'
kernel="$(uname -r)"
# os-release is a system-maintained shell-compatible file. Package-manager checks
# are used as a fallback for derivatives, never to mix package managers.
ID=unknown ID_LIKE=
if [[ -r /etc/os-release ]]; then . /etc/os-release; fi
case " $ID $ID_LIKE " in
    *" arch "*|*" garuda "*|*" manjaro "*|*" endeavouros "*) family=arch; manager=pacman ;;
    *" ubuntu "*|*" debian "*|*" linuxmint "*|*" pop "*) family=debian; manager=apt-get ;;
    *" opensuse "*|*" suse "*|*" opensuse-tumbleweed "*|*" opensuse-leap "*) family=suse; manager=zypper ;;
    *" fedora "*|*" rhel "*) family=fedora; manager=dnf ;;
    *) family=manual; manager=none ;;
esac
# A distribution can expose an immutable host and a mutable container; do not
# attempt package or driver installation on immutable rpm-ostree hosts.
if [[ -e /run/ostree-booted ]]; then family=manual; manager=none; fi
log "Distribution: $ID ($family); kernel: $kernel; architecture: $(uname -m)"
if command -v mokutil >/dev/null; then mokutil --sb-state 2>/dev/null || true; fi
module_ready(){
    [[ -d /sys/module/v4l2loopback ]] ||
        { command -v modinfo >/dev/null && modinfo -k "$kernel" v4l2loopback >/dev/null 2>&1; }
}
headers_ready(){
    local tree="/lib/modules/$kernel/build"
    [[ -d "$tree" && -f "$tree/Makefile" ]] || return 1
    if [[ -r "$tree/include/config/kernel.release" ]]; then
        [[ "$(cat "$tree/include/config/kernel.release")" == "$kernel" ]] || return 1
    fi
}
installed(){
    case "$family" in
        arch) pacman -Q "$1" >/dev/null 2>&1 ;;
        debian) [[ "$(dpkg-query -W -f='${db:Status-Status}' "$1" 2>/dev/null || true)" == installed ]] ;;
        fedora|suse) rpm -q "$1" >/dev/null 2>&1 ;;
        *) return 1 ;;
    esac
}
available(){
    installed "$1" && return 0
    case "$family" in
        arch) pacman -Si "$1" >/dev/null 2>&1 ;;
        debian) apt-cache show "$1" 2>/dev/null | grep -q '^Package:' ;;
        *) return 0 ;; # DNF/zypper resolve availability in the actual transaction.
    esac
}
install_missing(){
    local package
    local missing=()
    local -A seen=()
    for package in "$@"; do
        [[ -z "${seen[$package]+x}" ]] || continue
        seen[$package]=1
        if ! installed "$package"; then missing+=("$package"); fi
    done
    if (( ${#missing[@]} == 0 )); then log 'All requested packages already installed'; return 0; fi
    printf 'Missing packages: %s\n' "${missing[*]}"
    if (( check_only )); then return 0; fi
    log 'Review the package transaction before approving. No full system upgrade is requested.'
    case "$family" in
        arch) sudo pacman -S --needed "${missing[@]}" ;;
        debian) sudo apt-get install "${missing[@]}" ;;
        fedora) sudo dnf install "${missing[@]}" ;;
        suse) sudo zypper install "${missing[@]}" ;;
        *) return 1 ;;
    esac || die 'Package transaction failed. Use your distro-supported update procedure; never force dependencies or upgrade OpenSSL alone.'
}
if (( ! check_only )); then
    [[ $EUID -ne 0 ]] || die 'Run as a regular desktop user, not root.'
    command -v sudo >/dev/null || die 'sudo is required for system changes.'
fi
if [[ "$manager" != none ]]; then command -v "$manager" >/dev/null || die "Missing package manager: $manager"; fi
desktop_packages=()
camera_packages=()
if (( ! camera_only )); then
    desktop_packages=()
    qt_packages=()
    case "$family" in
        arch) desktop_packages=(base-devel cmake ninja git openssl); qt_packages=(qt6-base qt6-multimedia qt6-wayland) ;;
        debian) desktop_packages=(build-essential cmake ninja-build git openssl pkg-config libgl1-mesa-dev); qt_packages=(qt6-base-dev qt6-multimedia-dev qt6-wayland) ;;
        fedora) desktop_packages=(gcc gcc-c++ make cmake ninja-build git openssl pkgconf-pkg-config); qt_packages=(qt6-qtbase-devel qt6-qtmultimedia-devel qt6-qtwayland) ;;
        suse) desktop_packages=(gcc gcc-c++ make cmake ninja git openssl pkg-config); qt_packages=(qt6-base-devel qt6-multimedia-devel qt6-wayland) ;;
        manual) log 'Unknown or immutable distribution: use an existing C++17/CMake/Ninja/Qt installation; no packages will be installed.' ;;
    esac
    # A user-provided Qt SDK avoids installing an older distribution Qt.
    if [[ -z "${CMAKE_PREFIX_PATH:-}" ]]; then desktop_packages+=("${qt_packages[@]}"); fi
fi
if (( ! desktop_only )); then
    log 'Virtual camera preflight'
    if module_ready; then log "Existing v4l2loopback module for $kernel detected; no headers or DKMS required."
    else log "No available module for $kernel; matching headers or a distro-provided kernel module are required."
    fi
    camera_packages=()
    if ! command -v v4l2-ctl >/dev/null; then
        case "$family" in arch|debian|fedora) camera_packages+=(v4l-utils);; suse) camera_packages+=(v4l-utils);; esac
    fi
    if ! command -v modprobe >/dev/null || ! command -v modinfo >/dev/null; then
        [[ "$family" == manual ]] || camera_packages+=(kmod)
    fi
    case "$family" in
        arch|debian|suse)
            if ! command -v v4l2loopback-ctl >/dev/null; then camera_packages+=(v4l2loopback-utils); fi ;;
        fedora)
            if ! command -v v4l2loopback-ctl >/dev/null; then camera_packages+=(v4l2loopback); fi ;;
    esac
    if ! module_ready; then
        case "$family" in
            arch)
                if ! headers_ready; then
                    pkgbase_file="/usr/lib/modules/$kernel/pkgbase"
                    [[ -r "$pkgbase_file" ]] || die "No metadata for $kernel. Boot the installed kernel or manually provide its matching headers; --desktop-only remains available."
                    read -r pkgbase < "$pkgbase_file"
                    [[ "$pkgbase" =~ ^[a-zA-Z0-9@._+-]+$ ]] || die 'Invalid kernel package metadata.'
                    headers="$pkgbase-headers"
                    if installed "$headers"; then
                        printf 'Installed: %s\nRunning: %s\n' "$(pacman -Q "$headers")" "$kernel" >&2
                        die 'Installed headers do not match the booted kernel. Check bootloader and installed kernels; --desktop-only still works.'
                    fi
                    available "$headers" || die "No matching header package candidate: $headers. Custom kernels need their own build tree."
                    camera_packages+=("$headers")
                fi
                camera_packages+=(dkms v4l2loopback-dkms) ;;
            debian)
                if ! headers_ready; then
                    headers="linux-headers-$kernel"
                    available "$headers" || die "Exact headers $headers unavailable. Boot a supported installed kernel or provide its matching headers."
                    camera_packages+=("$headers")
                fi
                camera_packages+=(dkms v4l2loopback-dkms) ;;
            fedora)
                if ! headers_ready; then camera_packages+=("kernel-devel-$kernel"); fi
                camera_packages+=(akmods akmod-v4l2loopback)
                log 'Fedora module packages may require an already configured RPM Fusion repository. No repositories will be added.' ;;
            suse)
                flavor="${kernel##*-}"
                [[ "$flavor" =~ ^[a-zA-Z0-9_]+$ ]] || die 'Unrecognized SUSE kernel flavor.'
                camera_packages+=("v4l2loopback-kmp-$flavor")
                log 'SUSE uses a matching KMP; no external repositories will be added.' ;;
            manual)
                die "No module for $kernel. Install a compatible v4l2loopback module with your distro's tools, then rerun; --desktop-only is available." ;;
        esac
    fi
fi
# Resolve kernel requirements before any package transaction, including desktop dependencies.
if [[ "$family" != manual ]]; then
    install_missing "${desktop_packages[@]}" "${camera_packages[@]}"
fi
if (( ! check_only && ! camera_only )); then
    for cmd in git cmake ninja openssl c++; do command -v "$cmd" >/dev/null || die "Missing desktop tool: $cmd"; done
fi
if (( ! desktop_only )); then
    if (( ! check_only )); then
        for cmd in modprobe modinfo v4l2-ctl; do command -v "$cmd" >/dev/null || die "Missing webcam tool: $cmd"; done
        if ! module_ready; then
            case "$family" in
                arch|debian)
                    headers_ready || die "Headers do not match $kernel. Reboot into a matching installed kernel."
                    sudo dkms autoinstall -k "$kernel" ;;
                fedora)
                    headers_ready || die "Kernel-devel does not match $kernel. Reboot or install exact matching development files."
                    sudo akmods --force --kernels "$kernel" ;;
            esac
            sudo depmod -a "$kernel"
        fi
        module_ready || die "No usable module for $kernel. Check DKMS/akmods/KMP logs, kernel compatibility and Secure Boot signing."
        if (( persist )) && ! modinfo -k "$kernel" v4l2loopback >/dev/null 2>&1; then
            die "Module is loaded but absent from disk for $kernel. Persistent setup requires an installed module; boot the matching kernel or omit --persist-camera."
        fi
    fi
fi
if (( check_only )); then log 'Read-only preflight complete; no system changes made.'; exit 0; fi
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT

if (( ! camera_only )); then
    log 'Building CamRelay from a fresh checkout (your existing clone is not modified)'
    git clone --depth 1 --branch main https://github.com/Anshul-sys32/CamRelay.git "$tmp/source"
    git -C "$tmp/source" rev-parse --short HEAD
    jobs="$(nproc)"
    if (( jobs > 4 )); then jobs=4; fi
    cmake -S "$tmp/source" -B "$tmp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release || die "Configure failed. CamRelay requires Qt 6.5+ (Widgets, Network, Multimedia); set CMAKE_PREFIX_PATH to a compatible Qt SDK if your distro provides an older version."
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

if (( desktop_only )); then
    log 'Desktop installation complete (preview-only; no webcam driver changes)'
    printf '%s\n' 'Launch from your application menu or ~/.local/bin/camrelay.'
    exit 0
fi

# This helper never unloads the module or removes/reconfigures an existing device.
cat > "$tmp/camera-setup" <<'HELPER'
#!/usr/bin/env bash
set -euo pipefail
export PATH=/usr/local/sbin:/usr/local/bin:/usr/bin:/usr/sbin:/sbin:/bin
export LC_ALL=C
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
# Older loopback releases support initial modprobe options even when
# runtime device creation is unavailable. Never unload an existing module.
if command -v udevadm >/dev/null; then udevadm settle; fi
if find_camrelay; then exit 0; fi
for n in $(seq 10 63); do
    [[ ! -e "/dev/video$n" && ! -e "/sys/class/video4linux/video$n" ]] || continue
    if [[ ! -d /sys/module/v4l2loopback ]]; then
        if ! modprobe v4l2loopback video_nr="$n" card_label=CamRelay exclusive_caps=1 >&2; then
            printf 'Module load failed. Check kernel logs and Secure Boot/module signing.\n' >&2; exit 1
        fi
    elif command -v v4l2loopback-ctl >/dev/null; then
        if ! v4l2loopback-ctl add -n CamRelay -x 1 "/dev/video$n" >&2; then
            printf 'Dynamic device creation failed; existing webcams have been left untouched. Check loopback utility/module compatibility.\n' >&2; exit 1
        fi
    else
        printf 'Already-loaded module needs a compatible v4l2loopback-ctl to add a device safely.\n' >&2; exit 1
    fi
    if command -v udevadm >/dev/null; then udevadm settle; fi
    find_camrelay && exit 0
    printf 'New webcam could not be verified. Check existing module parameters and device permissions.\n' >&2; exit 1
done
printf 'No free video device number from 10 to 63.\n' >&2
exit 1
HELPER
log 'Creating or reusing the CamRelay system webcam'
device="$(sudo bash "$tmp/camera-setup")"
[[ "$device" =~ ^/dev/video[0-9]+$ && -c "$device" ]] || die 'Virtual webcam device verification failed.'
printf 'Virtual webcam: %s\n' "$device"

if (( persist )); then
    [[ -d /run/systemd/system ]] && command -v systemctl >/dev/null || die 'Persistent setup requires running systemd; webcam is already created for this boot.'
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
