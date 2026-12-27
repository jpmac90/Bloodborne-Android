#!/usr/bin/env bash
# The app with the enemy panel, made from a released APK of the same version: only bb-probe (src/) and the app's Java are
# built, everything else (libbbgpu, libbbcpu, the game patches, drivers, icon) is taken unchanged from the release, so neither
# the GPU library's dependencies nor the game's eboot are needed.
# usage: build_enemy_apk.sh <Bloodborne-2.5.2.apk> [out.apk]
#   BB_ANDROID_SDK (platforms/android-35, build-tools/35.0.0), BB_NDK (r29), as for the other scripts; JDK 17+, python3, git, curl.
#   BB_ENEMY_PACKAGE: the app's package name. The default is not the release's: it installs next to it, with its own
#   settings and saves. (The release's own name would need the release removed first: the signature differs.)
#   BB_KEYSTORE, BB_KEYSTORE_PASS_FILE, BB_KEY_ALIAS: your key; without them one is made in .local-deps/android and used again.
set -euo pipefail
[[ $# -ge 1 && -f $1 ]] || { sed -n 's/^# usage: /usage: /p' "$0" >&2; exit 2; }
apk=$(cd -- "$(dirname -- "$1")" && pwd)/$(basename -- "$1")
target=${2:-}; [[ -z $target || $target == /* ]] || target=$PWD/$target
cd -- "$(dirname -- "$0")/../.."
. tools/android/host.sh
sdk=${BB_ANDROID_SDK:-"$PWD/.local-deps/android/sdk"}
ndk=${BB_NDK:-$PWD/.local-deps/android/sdk/ndk/29.0.14206865}
build_tools=$sdk/build-tools/35.0.0 android_jar=$sdk/platforms/android-35/android.jar
package=${BB_ENEMY_PACKAGE:-local.hunter.enemystats}
version=$(sed -n 's/.*android:versionName="\([^"]*\)".*/\1/p' tools/android/frontend/AndroidManifest.xml)
target=${target:-$PWD/out/enemy/Bloodborne-$version-enemy-stats.apk}
llvm=$(ndk_llvm "$ndk")
clang=$llvm/bin/aarch64-linux-android30-clang
for need in "$clang" "$android_jar" "$build_tools/aapt" "$build_tools/d8" "$build_tools/zipalign" "$build_tools/apksigner"; do
    [[ -e $need ]] || { echo "Missing: $need (set BB_ANDROID_SDK and BB_NDK)" >&2; exit 1; }
done
[[ $package =~ ^[a-z][a-z0-9_]*(\.[a-z][a-z0-9_]*)+$ ]] || { echo "Not a package name: $package" >&2; exit 1; }
released=$("$build_tools/aapt" dump badging "$apk" | sed -n "s/^package:.* versionName='\([^']*\)'.*/\1/p")
[[ $released == "$version" ]] || { echo "This source is $version, the APK is ${released:-unreadable}: use the release of the same version" >&2; exit 1; }

out=$PWD/out/enemy; rm -rf "$out"; mkdir -p "$out"/{apk,runtime,classes,dex,res,atrac9} .local-deps/android
echo "1/5 Unpacking $(basename "$apk")"
python3 -I - "$apk" "$out" <<'PY'
import hashlib, sys, tarfile, zipfile
apk, out = sys.argv[1:]
with zipfile.ZipFile(apk) as z:
    z.extractall(out + '/apk', [n for n in z.namelist() if n.startswith(('assets/', 'lib/')) or n == 'res/drawable/icon.png'])
payload = out + '/apk/assets/runtime.payload'
if hashlib.sha256(open(payload, 'rb').read()).hexdigest() != open(out + '/apk/assets/runtime.sha256').read().split()[0]:
    sys.exit('The runtime archive inside the APK is damaged')
with tarfile.open(payload) as tar:
    for name in ('libbbgpu.so', 'libbbcpu.so', 'libc++_shared.so'):
        with open(out + '/runtime/' + name, 'wb') as f: f.write(tar.extractfile('bbport/bionic/lib/' + name).read())
PY

echo "2/5 bb-probe (NDK)"
[[ -d third_party/LibAtrac9/C/src ]] || git submodule update --init --depth 1 third_party/LibAtrac9
for source in third_party/LibAtrac9/C/src/*.c; do
    "$clang" -std=c99 -O2 -w -fPIC -c "$source" -o "$out/atrac9/$(basename "${source%.c}").o"
done
"$llvm/bin/llvm-ar" rcs "$out/libatrac9.a" "$out"/atrac9/*.o
enemy=()
for source in host enemy_stats; do
    "$clang++" -std=c++17 -O2 -g "-ffile-prefix-map=$PWD/=" -Wall -Wextra -fPIC -DENEMY_STATS_COPIED_ROWS -DENEMY_STATS_MAX_TRIS=4096 -isystem third_party/bbhost/include \
        -c "src/enemy/$source.cpp" -o "$out/enemy-$source.o"
    enemy+=("$out/enemy-$source.o")
done
# As build_bionic.sh links it. libc++_shared.so is the release's own: libbbgpu.so needs it too.
"$clang" -fuse-ld=lld -std=c11 -O2 -g "-ffile-prefix-map=$PWD/=" -Wall -Wextra -Werror -pthread -I. -Isrc \
    src/probe.c src/runtime*.c src/vulkan_smoke.c "${enemy[@]}" "$out/libatrac9.a" -lm \
    -L"$out/runtime" -lbbgpu -lbbcpu -lc++_shared -Wl,-rpath,'$ORIGIN/../lib' -rdynamic -pie -o "$out/runtime/bb-probe"
"$llvm/bin/llvm-strip" --strip-debug "$out/runtime/bb-probe"

echo "3/5 The app's Java"
steam_libs=$PWD/.local-deps/android/steam-libs
[[ -f $steam_libs/jars.txt ]] || bash tools/android/fetch_steam_libs.sh
lib_jars=(); while read -r jar; do lib_jars+=("$steam_libs/jars/$jar"); done < "$steam_libs/jars.txt"
find tools/android/frontend/src -name '*.java' > "$out/sources.txt"
javac -encoding UTF-8 --release 8 -Xlint:-options -classpath "$android_jar:$(IFS=:; echo "${lib_jars[*]}")" -d "$out/classes" "@$out/sources.txt"
mapfile -t classes < <(find "$out/classes" -name '*.class')
"$build_tools/d8" --release --min-api 28 --lib "$android_jar" --output "$out/dex" "${classes[@]}" "${lib_jars[@]}"

echo "4/5 Packing"
python3 -I - "$out" <<'PY'
import hashlib, os, sys, tarfile
out = sys.argv[1]
payload, new = out + '/apk/assets/runtime.payload', out + '/runtime.new'
with tarfile.open(payload) as old, tarfile.open(new, 'w:gz', compresslevel=6, format=tarfile.PAX_FORMAT) as tar:
    replaced = 0
    for member in old:
        data = old.extractfile(member) if member.isfile() else None
        if member.name == 'bbport/bionic/bin/bb-probe':
            member.size = os.path.getsize(out + '/runtime/bb-probe'); data = open(out + '/runtime/bb-probe', 'rb'); replaced += 1
        tar.addfile(member, data)
if replaced != 1: sys.exit('bb-probe is not in the runtime archive')
os.replace(new, payload)
with open(out + '/apk/assets/runtime.sha256', 'w') as f: f.write(hashlib.sha256(open(payload, 'rb').read()).hexdigest() + '\n')
PY
cp -r tools/android/frontend/res/. "$out/res/"
[[ -f $out/apk/res/drawable/icon.png ]] && { rm -f "$out/res/drawable/icon.xml"; cp "$out/apk/res/drawable/icon.png" "$out/res/drawable/"; }
# Only the package, what must be unique on a phone, and the name change; the classes keep their names (the present bridge is bound to them).
sed -e "s/package=\"com.ducvd89.bloodborne\"/package=\"$package\"/" \
    -e "s/android:authorities=\"com.ducvd89.bloodborne.reports\"/android:authorities=\"$package.reports\"/" \
    -e "s/android:taskAffinity=\"com.ducvd89.bloodborne.atlas\"/android:taskAffinity=\"$package.atlas\"/" \
    -e "s/<application android:label=\"Bloodborne\"/<application android:label=\"Bloodborne (enemy stats)\"/" \
    tools/android/frontend/AndroidManifest.xml > "$out/AndroidManifest.xml"
[[ $(grep -c "\"$package" "$out/AndroidManifest.xml") == 3 ]] || { echo "The manifest changed: check the sed lines above" >&2; exit 1; }
"$build_tools/aapt" package -f -M "$out/AndroidManifest.xml" -S "$out/res" -A "$out/apk/assets" -I "$android_jar" -0 payload -0 zip -F "$out/unsigned.apk"
python3 -I - "$out" <<'PY'
import sys, zipfile
from pathlib import Path
out = Path(sys.argv[1])
with zipfile.ZipFile(out/'unsigned.apk', 'a', compression=zipfile.ZIP_DEFLATED) as z:
    for p in sorted((out/'dex').glob('*.dex')): z.write(p, p.name)
    for p in sorted((out/'apk/lib').rglob('*.so')): z.write(p, str(p.relative_to(out/'apk')))
PY
"$build_tools/zipalign" -f 4 "$out/unsigned.apk" "$out/aligned.apk"

echo "5/5 Signing"
if [[ -n ${BB_KEYSTORE:-} ]]; then
    sign=(--ks "$BB_KEYSTORE" --ks-pass "file:${BB_KEYSTORE_PASS_FILE:?names the file with the password}" --ks-key-alias "${BB_KEY_ALIAS:-bloodborne}")
else
    key=$PWD/.local-deps/android/enemy-stats.keystore # keep it: an update must have the same key
    [[ -f $key ]] || keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias dev \
        -dname 'CN=Personal enemy stats build' -keyalg RSA -keysize 2048 -validity 10000
    sign=(--ks "$key" --ks-pass pass:android --key-pass pass:android)
fi
mkdir -p "$(dirname "$target")"
"$build_tools/apksigner" sign "${sign[@]}" --out "$target" "$out/aligned.apk"
"$build_tools/apksigner" verify "$target"
echo "Built $target ($package)"
