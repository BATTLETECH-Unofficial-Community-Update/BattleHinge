#!/usr/bin/env bash
# Preloads BattleHinge into a host that starts a real .NET 10 runtime and checks which Assembly-CSharp it loads.
# Needs the .NET 10 SDK and a C compiler. BH_LIB picks the loader under test (default: the one just built).
# EXPECT=ORIG is the control for a loader that is known not to redirect; it still requires the loader to have run.
set -eu

HERE="$(cd "$(dirname "$0")" && pwd -P)"
REPO_ROOT="$(cd "${HERE}/../.." && pwd -P)"
EXPECT="${EXPECT:-SHIMMED}"

if [ "$(uname -s)" = "Darwin" ]; then
  MAC=1
  BH_LIB="${BH_LIB:-${REPO_ROOT}/build/posix/libbattlehinge.dylib}"
  CORECLR=libcoreclr.dylib
else
  MAC=0
  BH_LIB="${BH_LIB:-${REPO_ROOT}/build/posix/libbattlehinge.so}"
  CORECLR=libcoreclr.so
fi
test -f "${BH_LIB}"

# "Microsoft.NETCore.App 10.0.x [<dir>]": the newest 10.0 runtime.
RUNTIME_DIR="$(dotnet --list-runtimes | sed -n 's/^Microsoft\.NETCore\.App \(10\.[^ ]*\) \[\(.*\)\]$/\2\/\1/p' | tail -n 1)"
test -f "${RUNTIME_DIR}/${CORECLR}"
echo "runtime: ${RUNTIME_DIR}"
if [ "${MAC}" = 1 ]; then
  echo "libcoreclr open imports: $(nm -u "${RUNTIME_DIR}/${CORECLR}" | grep '^_open' | tr '\n' ' ')"
fi

# pwd -P: macOS temp folders sit behind a /var symlink, and the loader compares path prefixes.
WORK="$(cd "$(mktemp -d)" && pwd -P)"
trap 'rm -rf "${WORK}"' EXIT

cp -R "${HERE}/game" "${HERE}/probe" "${WORK}/"
dotnet build "${WORK}/game/Game.csproj" -c Release -o "${WORK}/orig" --nologo -v quiet
cp -R "${HERE}/game" "${WORK}/game-shimmed"
dotnet build "${WORK}/game-shimmed/Game.csproj" -c Release -o "${WORK}/shimmed" -p:Shimmed=true --nologo -v quiet
dotnet build "${WORK}/probe/Probe.csproj" -c Release -o "${WORK}/probe-out" -p:GameAssembly="${WORK}/orig/Assembly-CSharp.dll" --nologo -v quiet

if [ "${MAC}" = 1 ]; then
  GAME="${WORK}/Probe.app/Contents/Resources"
  HOST="${WORK}/Probe.app/Contents/MacOS/host"
  MANAGED="${GAME}/Data/Managed"
else
  GAME="${WORK}/player"
  HOST="${GAME}/host"
  MANAGED="${GAME}/Managed"
fi
mkdir -p "$(dirname "${HOST}")" "${MANAGED}" "${GAME}/Mods/ModTek/lib" "${GAME}/Mods/.modtek/AssembliesShimmed"
# The mod start script's link, which the loader must not prefer over Data/.
if [ "${MAC}" = 1 ]; then ln -s Data "${GAME}/BattleTech_Data"; fi

cp "${WORK}/orig/Assembly-CSharp.dll" "${MANAGED}/"
cp "${WORK}/shimmed/Assembly-CSharp.dll" "${GAME}/Mods/.modtek/AssembliesShimmed/"
cp "${WORK}/probe-out/BhProbe.dll" "${GAME}/Mods/ModTek/lib/"
printf '[General]\nenabled=true\ntarget_assembly=Mods\\ModTek\\lib\\BhProbe.dll\n' > "${GAME}/battlehinge_config.ini"

if [ "${MAC}" = 1 ]; then
  cc -std=c11 -Wall -Wextra -Werror "${HERE}/host.c" -o "${HOST}"
  OUTPUT="$(DYLD_INSERT_LIBRARIES="${BH_LIB}" DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "${HOST}" "${RUNTIME_DIR}" "${RUNTIME_DIR}/${CORECLR}" "${MANAGED}")" || RC=$?
else
  cc -std=gnu11 -Wall -Wextra -Werror "${HERE}/host.c" -o "${HOST}" -ldl
  OUTPUT="$(LD_PRELOAD="${BH_LIB}" DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "${HOST}" "${RUNTIME_DIR}" "${RUNTIME_DIR}/${CORECLR}" "${MANAGED}")" || RC=$?
fi

LOG="${GAME}/battlehinge.log"
echo "${OUTPUT}"
cat "${LOG}"

fail() {
  echo "REAL RUNTIME RESULT: FAIL ($1)" >&2
  exit 1
}

[ "${RC:-0}" = 0 ] || fail "host exited ${RC}"
grep -q "posix coreclr: entry point returned" "${LOG}" || fail "the loader did not run its target"
[ "${OUTPUT}" = "loaded=${EXPECT}" ] || fail "expected loaded=${EXPECT}"
if [ "${EXPECT}" = SHIMMED ]; then
  grep -q "coreclr open.*Assembly-CSharp.dll -> .*AssembliesShimmed/Assembly-CSharp.dll" "${LOG}" || fail "no redirect in battlehinge.log"
fi
echo "REAL RUNTIME RESULT: PASS (loaded=${EXPECT})"
