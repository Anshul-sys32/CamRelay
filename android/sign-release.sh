#!/usr/bin/env bash
# Run with bash android/sign-release.sh [path/to/key.jks] [alias]
# Use --ci as the first argument to download the build for this exact checkout.
set -euo pipefail
umask 077
fail() { echo "$*" >&2; exit 1; }
android=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
mode=local
if [[ ${1:-} == --ci ]]; then mode=ci; shift; fi
key=${1:-}
alias_name=${2:-}
if [[ -z $key ]]; then read -r -p 'Existing JKS path (without quotes): ' key; fi
key=${key/#\~\//$HOME/}
[[ -f $key && -r $key ]] || fail "Cannot read JKS: $key"
if [[ $# -lt 2 ]]; then read -r -p 'Key alias (Enter for a single key): ' alias_name; fi
args=(--ks "$key" --ks-type JKS)
if [[ -n $alias_name ]]; then args+=(--ks-key-alias "$alias_name"); fi

sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}}
signer=$(command -v apksigner || true)
if [[ -x $sdk/build-tools/35.0.0/apksigner ]]; then
    signer=$sdk/build-tools/35.0.0/apksigner
elif [[ -z $signer && -d $sdk/build-tools ]]; then
    signer=$(find "$sdk/build-tools" -name apksigner -type f | sort -V | tail -1)
fi
[[ -x $signer ]] || fail 'Install apksigner or set ANDROID_HOME to your Android SDK root.'
out=$android/app/build/outputs/apk/release
mkdir -p "$out"
work=$(mktemp -d "$out/.sign.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
if [[ -n ${CAMRELAY_UNSIGNED_APK:-} ]]; then
    apk=$CAMRELAY_UNSIGNED_APK
elif [[ $mode == ci ]]; then
    repo=Anshul-sys32/CamRelay
    sha=$(git -C "$android" rev-parse HEAD)
    git -C "$android" diff --quiet HEAD -- . || fail 'Local Android edits detected. Build locally instead.'
    run=$(gh run list -R "$repo" --workflow validate.yml --branch main --event push --commit "$sha" --limit 1 --json databaseId --jq '.[0].databaseId // empty')
    [[ $run =~ ^[0-9]+$ ]] || fail "No main push run for $sha. Pull main or build locally."
    echo "Waiting for Android build $run ($sha)"
    while true; do
        state=$(gh run view "$run" -R "$repo" --json jobs --jq '[.jobs[] | select(.name == "android") | .conclusion][0] // empty')
        case $state in
            success) break ;;
            "") [[ $(gh run view "$run" -R "$repo" --json status -q .status) != completed ]] || fail 'Android job missing.'
                sleep 10 ;;
            *) fail "Android build: $state" ;;
        esac
    done
    gh run download "$run" -R "$repo" --name CamRelay-android-release-unsigned --dir "$work"
    apk=$work/app-release-unsigned.apk
else
    gradle_cmd=gradle
    if [[ -x $android/gradlew ]]; then gradle_cmd=$android/gradlew; fi
    "$gradle_cmd" -p "$android" :app:testDebugUnitTest :app:assembleRelease --no-daemon
    apk=$out/app-release-unsigned.apk
fi
[[ -s $apk ]] || fail 'Missing unsigned release APK.'
name=CamRelay-Android-release.apk
"$signer" sign "${args[@]}" --out "$work/$name" "$apk"
"$signer" verify --verbose --print-certs "$work/$name"
mv -f -- "$work/$name" "$out/$name"
sha256sum "$out/$name"
