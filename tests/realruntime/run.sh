#!/usr/bin/env bash
# Preloads BattleHinge into a host that starts a real .NET 10 runtime and checks which Assembly-CSharp it loads.
# Needs the .NET 10 SDK and a C compiler. BH_LIB picks the loader under test (default: the one just built).
set -eu

HERE="$(cd "$(dirname "$0")" && pwd -P)"
REPO_ROOT="$(cd "${HERE}/../.." && pwd -P)"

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

# "Microsoft.NETCore.App 10.0.x [<dir>]": the newest 10.0 runtime, unless explicitly selected.
RUNTIME_DIR="${RUNTIME_DIR:-$(dotnet --list-runtimes | sed -n 's/^Microsoft\.NETCore\.App \(10\.[^ ]*\) \[\(.*\)\]$/\2\/\1/p' | tail -n 1)}"
CORECLR_PATH="${CORECLR_PATH:-${RUNTIME_DIR}/${CORECLR}}"
test -f "${CORECLR_PATH}"
echo "runtime: ${RUNTIME_DIR}"
echo "coreclr: ${CORECLR_PATH}"
# pwd -P: macOS temp folders sit behind a /var symlink.
WORK="$(cd "$(mktemp -d)" && pwd -P)"
trap 'rm -rf "${WORK}"' EXIT

cp -R "${HERE}/game" "${HERE}/probe" "${WORK}/"
dotnet build "${WORK}/game/Game.csproj" -c Release -o "${WORK}/orig" -p:RuntimeDir="${RUNTIME_DIR}" --nologo -v quiet
cp -R "${HERE}/game" "${WORK}/game-shimmed"
dotnet build "${WORK}/game-shimmed/Game.csproj" -c Release -o "${WORK}/shimmed" -p:Shimmed=true -p:RuntimeDir="${RUNTIME_DIR}" --nologo -v quiet
dotnet build "${WORK}/probe/Probe.csproj" -c Release -o "${WORK}/probe-out" -p:GameAssembly="${WORK}/orig/Assembly-CSharp.dll" -p:RuntimeDir="${RUNTIME_DIR}" --nologo -v quiet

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
if [ "${MAC}" = 1 ]; then
  cc -std=c11 -Wall -Wextra -Werror "${HERE}/host.c" -o "${HOST}"
else
  cc -std=gnu11 -Wall -Wextra -Werror "${HERE}/host.c" -o "${HOST}" -ldl
fi

LOG="${GAME}/battlehinge.log"
fail() {
  echo "REAL RUNTIME RESULT: FAIL ($1)" >&2
  exit 1
}

for MODE in override no-override; do
  printf '[General]\nenabled=true\ntarget_assembly=Mods\\ModTek\\lib\\BhProbe.dll\n\n[AssemblyPaths]\n' > "${GAME}/battlehinge_config.ini"
  if [ "${MODE}" != no-override ]; then
    printf 'override=Mods/.modtek/AssembliesShimmed\n' >> "${GAME}/battlehinge_config.ini"
    EXPECTED_PATHS="${GAME}/Mods/.modtek/AssembliesShimmed:${MANAGED}:${GAME}/Mods/ModTek/lib"
    EXPECTED=SHIMMED
  else
    EXPECTED_PATHS="${MANAGED}:${GAME}/Mods/ModTek/lib"
    EXPECTED=ORIG
  fi
  rm -f "${LOG}"
  RC=0
  if [ "${MAC}" = 1 ]; then
    OUTPUT="$(DYLD_INSERT_LIBRARIES="${BH_LIB}" DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "${HOST}" "${RUNTIME_DIR}" "${CORECLR_PATH}" "${MANAGED}")" || RC=$?
  else
    OUTPUT="$(LD_PRELOAD="${BH_LIB}" DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "${HOST}" "${RUNTIME_DIR}" "${CORECLR_PATH}" "${MANAGED}")" || RC=$?
  fi

  echo "--- ${MODE} ---"
  echo "${OUTPUT}"
  if [ -f "${LOG}" ]; then cat "${LOG}"; fi

  [ "${RC}" = 0 ] || fail "${MODE}: host exited ${RC}"
  [ -f "${LOG}" ] || fail "${MODE}: missing loader log"
  grep -Fq "TRUSTED_PLATFORM_ASSEMBLIES: original=[" "${LOG}" || fail "${MODE}: missing original TPA"
  grep -Fq "${MANAGED}/Assembly-CSharp.dll] effective=[${RUNTIME_DIR}/System.Private.CoreLib.dll]" "${LOG}" || fail "${MODE}: TPA was not reduced from the original list to CoreLib"
  grep -Fq "APP_PATHS: original=[${MANAGED}] effective=[${EXPECTED_PATHS}]" "${LOG}" || fail "${MODE}: unexpected APP_PATHS"
  grep -q "Doorstop.Entrypoint.Start: create_delegate rc=0x00000000" "${LOG}" || fail "${MODE}: the fixed entry point was not invoked"
  grep -q "posix coreclr: entry point returned" "${LOG}" || fail "${MODE}: the loader did not run its target"
  [ "${OUTPUT}" = "loaded=${EXPECTED}" ] || fail "${MODE}: expected ${EXPECTED}"
done

echo "REAL RUNTIME RESULT: PASS (override=SHIMMED, no override=ORIG)"
