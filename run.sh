#!/usr/bin/env bash
# ============================================================================
#  run.sh - one-click launcher for travel_system (Git Bash / Linux / macOS)
#
#  Usage:
#    ./run.sh                           open the module selector
#    ./run.sh route                     member A: road-network navigation
#    ./run.sh memberb                   member B: recommendation / query / nearby / users
#    ./run.sh diary                     member C: travel diary community
#    ./run.sh --module=memberb --demo --shot-dir shots
#
#  What it does:
#    1. If the executable is missing, configures and builds with CMake (Release).
#    2. The build copies the Qt runtime and the MinGW runtime next to the
#       executable, so no PATH setup is normally required.
#    3. Runs from this folder so relative data/ paths resolve.
# ============================================================================
set -u

cd "$(dirname "$0")" || exit 1

EXE="build/bin/travel_system.exe"
[ -f "$EXE" ] || EXE="build/bin/travel_system"     # Linux / macOS have no .exe suffix

# --------------------------------------------------- 1. fallback: locate Qt bin
if [ -f "$EXE" ] && [ ! -f "build/bin/Qt6Core.dll" ] && [ ! -f "build/bin/libQt6Core.so.6" ]; then
    qt_bin=""
    if [ -n "${QTDIR:-}" ] && [ -f "$QTDIR/bin/Qt6Core.dll" ]; then
        qt_bin="$QTDIR/bin"
    fi
    for d in \
        "D:/Qt/6.11.1/mingw_64" "E:/Qt/6.11.1/mingw_64" "C:/Qt/6.11.1/mingw_64" \
        "D:/Qt/6.8.3/mingw_64"  "E:/Qt/6.8.3/mingw_64"  "C:/Qt/6.8.3/mingw_64" \
        "D:/Qt/6.5.0/mingw_64"  "E:/Qt/6.5.0/mingw_64"  "C:/Qt/6.5.0/mingw_64" \
        "/opt/Qt/6.6.0/gcc_64"; do
        [ -n "$qt_bin" ] && break
        [ -f "$d/bin/Qt6Core.dll" ] && qt_bin="$d/bin"
        [ -f "$d/lib/libQt6Core.so.6" ] && qt_bin="$d/lib"
    done
    if [ -n "$qt_bin" ]; then
        export PATH="$qt_bin:$PATH"
        echo "[run] Qt runtime added to PATH: $qt_bin"
    else
        echo "[run] WARNING: no Qt 6 runtime found; the GUI may fail to start."
        echo "[run]          Set QTDIR to your Qt mingw_64 folder and retry."
    fi
fi

# ------------------------------------------- 2. build automatically when missing
if [ ! -f "$EXE" ]; then
    echo "[run] build/bin/travel_system.exe not found, building with CMake..."

    cmake_exe="$(command -v cmake 2>/dev/null || true)"
    if [ -z "$cmake_exe" ]; then
        for c in "D:/Qt/Tools/CMake_64/bin/cmake.exe" \
                 "/c/Program Files/CMake/bin/cmake.exe"; do
            [ -x "$c" ] && cmake_exe="$c" && break
        done
    fi
    if [ -z "$cmake_exe" ]; then
        echo "[run] cmake not found. Install CMake or add it to PATH." >&2
        exit 1
    fi

    gen_args=""
    if command -v ninja >/dev/null 2>&1; then
        gen_args="-G Ninja"
    elif [ -x "D:/Qt/Tools/Ninja/ninja.exe" ]; then
        export PATH="D:/Qt/Tools/Ninja:$PATH"
        gen_args="-G Ninja"
    fi

    qt_args=""
    for d in "D:/Qt/6.11.1/mingw_64" "/d/Qt/6.11.1/mingw_64" \
             "E:/Qt/6.11.1/mingw_64" "C:/Qt/6.11.1/mingw_64"; do
        [ -d "$d/lib/cmake/Qt6" ] && qt_args="-DCMAKE_PREFIX_PATH=$d" && break
    done
    [ -n "${QTDIR:-}" ] && [ -z "$qt_args" ] && qt_args="-DCMAKE_PREFIX_PATH=$QTDIR"

    cc_args=""
    for g in "D:/Qt/Tools/mingw1310_64/bin/g++.exe" \
             "/d/Qt/Tools/mingw1310_64/bin/g++.exe"; do
        [ -x "$g" ] && cc_args="-DCMAKE_CXX_COMPILER=$g" && break
    done

    echo "[run] cmake = $cmake_exe"
    # shellcheck disable=SC2086
    "$cmake_exe" -S . -B build $gen_args -DCMAKE_BUILD_TYPE=Release $qt_args $cc_args || exit 1
    "$cmake_exe" --build build || exit 1

    # the executable only exists now, so re-resolve its name
    [ -f "build/bin/travel_system.exe" ] && EXE="build/bin/travel_system.exe"
    [ -f "$EXE" ] || { echo "[run] build finished but $EXE is missing." >&2; exit 1; }
fi

# -------------------------------------------------------------------- 3. launch
echo "[run] starting $EXE $*"
echo
exec "$EXE" "$@"
