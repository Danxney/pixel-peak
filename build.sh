#!/system/bin/sh
# Build the Pixel Peak game APK on this phone: clang++ C++ -> .so,
# aapt2 + javac + d8 for the Java shell, then sign.  Usage:  sh build.sh
#
# Why the explicit -I / -resource-dir flags below: in this environment
# clang's driver finds its own path as /apex/com.android.runtime/bin/
# linker64 (the harness launches binaries through the Android linker),
# so it guesses the wrong resource dir and include paths. Passing the
# real ones from $PREFIX fixes compilation. compile-only works because
# the driver then runs cc1 in-process; --target is avoided (it makes
# the driver try to exec itself as a subprocess and fail).
set -eu

cd "$(dirname "$0")"
MIN_SDK=${MIN_SDK:-26}
TARGET_SDK=${TARGET_SDK:-35}
VERSION_CODE=${VERSION_CODE:-1}
VERSION_NAME=${VERSION_NAME:-1.0}
KEYSTORE=${KEYSTORE:-$HOME/.android/debug.keystore}
KS_ALIAS=${KS_ALIAS:-androiddebugkey}
KS_PASS=${KS_PASS:-android}
export KS_PASS

fail() { echo "build: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null 2>&1 || fail "$1 is not installed."; }
[ -n "${PREFIX:-}" ] || fail "PREFIX is not set (run inside AndroidHarness)."
[ -f "$PREFIX/lib/libc++_shared.so" ] || fail "libc++_shared.so not found under \$PREFIX/lib."
[ -f /system/lib64/liblog.so ] || fail "/system/lib64/liblog.so not found (building on an Android device is expected)."

for tool in aapt2 javac jar d8 apksigner keytool clang++ python3; do need "$tool"; done
LLD="$PREFIX/bin/ld.lld"
[ -x "$LLD" ] || LLD=$(command -v ld.lld || true)
[ -n "$LLD" ] && [ -x "$LLD" ] || fail "ld.lld not found."

CLANG_VER=$(clang++ --version | sed -n 's/.*clang version \([0-9][0-9]*\).*/\1/p' | head -n 1)
CLANG_RES="$PREFIX/lib/clang/$CLANG_VER"
[ -d "$CLANG_RES" ] || fail "clang resource dir $CLANG_RES not found."

if [ -z "${ANDROID_JAR:-}" ]; then
    ANDROID_JAR=$(ls -d "$HOME"/android-sdk/platforms/android-*/android.jar 2>/dev/null | sort | tail -n 1 || true)
fi
[ -n "${ANDROID_JAR:-}" ] && [ -f "$ANDROID_JAR" ] || fail "android.jar not found. Run android_sdk_install, or set ANDROID_JAR."

PACKAGE=$(sed -n 's/.*package="\([^"]*\)".*/\1/p' AndroidManifest.xml | head -n 1)
[ -n "$PACKAGE" ] || fail "AndroidManifest.xml has no package attribute"

rm -rf build
mkdir -p build/classes build/dex build/gen build/native/lib/arm64-v8a

# ---- 1. Native C++ -> lib/arm64-v8a/libpixelpeak.so ------------------------
echo "build: compiling cpp/game.cpp + cpp/jni.cpp (C++17, arm64-v8a)"
for src in cpp/game.cpp cpp/jni.cpp; do
    obj="build/native/$(basename "$src" .cpp).o"
    clang++ -O2 -std=c++17 -fPIC \
        -I"$PREFIX/include/c++/v1" \
        -I"$PREFIX/include/aarch64-linux-android" \
        -I"$PREFIX/include" \
        -resource-dir "$CLANG_RES" \
        -c "$src" -o "$obj"
done

echo "build: linking libpixelpeak.so"
"$LLD" -shared -soname libpixelpeak.so \
    -o build/native/lib/arm64-v8a/libpixelpeak.so \
    build/native/game.o build/native/jni.o \
    -L"$PREFIX/lib" -lc++_shared \
    -L/system/lib64 -lc -lm -ldl -llog \
    --gc-sections
# The C++ standard library ships inside the APK, like an NDK shared-stdlib build.
cp "$PREFIX/lib/libc++_shared.so" build/native/lib/arm64-v8a/libc++_shared.so
ASSEFFER=""
[ -d assets ] && ASSEFFER="-A assets"

# ---- 2. Resources + manifest ----------------------------------------------
LINK_INPUTS=""
if [ -d res ] && [ -n "$(ls -A res 2>/dev/null)" ]; then
    aapt2 compile --dir res -o build/res.zip
    LINK_INPUTS="build/res.zip"
fi
aapt2 link -I "$ANDROID_JAR" --manifest AndroidManifest.xml \
    --java build/gen --min-sdk-version "$MIN_SDK" --target-sdk-version "$TARGET_SDK" \
    --version-code "$VERSION_CODE" --version-name "$VERSION_NAME" \
    $ASSEFFER -o build/base.apk $LINK_INPUTS

# ---- 3. Java -> dex ---------------------------------------------------------
find src build/gen -name '*.java' > build/sources.txt
[ -s build/sources.txt ] || fail "no .java sources under src/"
javac -source 8 -target 8 -bootclasspath "$ANDROID_JAR" -Xlint:-options \
    -d build/classes @build/sources.txt
jar cf build/classes.jar -C build/classes .
d8 --min-api "$MIN_SDK" --lib "$ANDROID_JAR" --output build/dex build/classes.jar

# ---- 4. Assemble unsigned.apk ----------------------------------------------
# Append, never re-zip: entries already in base.apk keep their offsets, so
# resources.arsc stays stored and 4-byte aligned (required for targetSdk 30+).
# The .so files are stored uncompressed with their data aligned to 16 KiB in
# the zip, which is what the loader needs to mmap them from the APK.
cp build/base.apk build/unsigned.apk
python3 - <<'PYEOF'
import shutil, struct, zipfile

ALIGN = 16384
libs = ["build/native/lib/arm64-v8a/libpixelpeak.so",
        "build/native/lib/arm64-v8a/libc++_shared.so"]

zf = zipfile.ZipFile("build/unsigned.apk", "a", compression=zipfile.ZIP_DEFLATED)
# In append mode the first new local header is written at start_dir (where
# the old central directory began), NOT at the then-current fp position
# (end of that central directory). Track header offsets explicitly.
next_header = zf.start_dir
for path in libs:
    arc = "lib/arm64-v8a/" + path.rsplit("/", 1)[-1]
    with open(path, "rb") as f:
        blob = f.read()
    raw = (-(next_header + 30 + len(arc.encode()))) % ALIGN
    extra_len = raw if raw >= 8 else raw + ALIGN
    # One well-formed padding subfield (tag 0xd935, the one zipalign uses)
    # filling the whole extra field. Its payload starts with the required
    # alignment as uint32: apksigner reads that and re-pads while signing
    # (it expands resources.arsc's extra field by a few bytes, which would
    # otherwise shift these entries off-alignment). Loose zero padding
    # encodes alignment 0 and gets shifted; apksigner's strict ZIP parser
    # also rejects malformed extra fields.
    info = zipfile.ZipInfo(arc)
    info.compress_type = zipfile.ZIP_STORED
    info.external_attr = 0o755 << 16
    info.extra = (struct.pack("<HHI", 0xD935, extra_len - 4, ALIGN)
                  + b"\x00" * (extra_len - 8))
    zf.writestr(info, blob)
    next_header += 30 + len(arc.encode()) + extra_len + len(blob)
    print("build: added %s (zip data offset aligned to %d)" % (arc, ALIGN))

zf.write("build/dex/classes.dex", "classes.dex")
zf.close()
PYEOF

# ---- 5. Sign ------------------------------------------------------------------
if [ ! -f "$KEYSTORE" ]; then
    mkdir -p "$(dirname "$KEYSTORE")"
    keytool -genkeypair -keystore "$KEYSTORE" -storepass "$KS_PASS" -keypass "$KS_PASS" \
        -alias "$KS_ALIAS" -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Android Debug,O=Android,C=US"
fi

OUT="build/$PACKAGE.apk"
apksigner sign --ks "$KEYSTORE" --ks-key-alias "$KS_ALIAS" \
    --ks-pass env:KS_PASS --key-pass env:KS_PASS --out "$OUT" build/unsigned.apk
apksigner verify "$OUT"

echo "APK: $(pwd)/$OUT"
echo "Package: $PACKAGE"
