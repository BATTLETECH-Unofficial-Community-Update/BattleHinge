#!/usr/bin/env bash
# Preloads BattleHinge into a host that starts a real .NET 10 runtime and checks the minimal bootstrap TPA and managed dependency resolution.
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

RUNTIME_DIR="${RUNTIME_DIR:-$(dotnet --list-runtimes | sed -n 's/^Microsoft\.NETCore\.App \(10\.[^ ]*\) \[\(.*\)\]$/\2\/\1/p' | tail -n 1)}"
CORECLR_PATH="${CORECLR_PATH:-${RUNTIME_DIR}/${CORECLR}}"
test -f "${CORECLR_PATH}"
echo "runtime: ${RUNTIME_DIR}"
echo "coreclr: ${CORECLR_PATH}"
WORK="$(cd "$(mktemp -d)" && pwd -P)"
trap 'rm -rf "${WORK}"' EXIT

cp -R "${HERE}/probe" "${HERE}/dependency" "${WORK}/"
dotnet build "${WORK}/probe/Probe.csproj" -c Release -o "${WORK}/probe-out" -p:RuntimeDir="${RUNTIME_DIR}" --nologo -v quiet

if [ "${MAC}" = 1 ]; then
  GAME="${WORK}/Probe.app/Contents/Resources"
  HOST="${WORK}/Probe.app/Contents/MacOS/host"
  MANAGED="${GAME}/Data/Managed"
else
  GAME="${WORK}/player"
  HOST="${GAME}/host"
  MANAGED="${GAME}/Managed"
fi
mkdir -p "$(dirname "${HOST}")" "${MANAGED}" "${GAME}/Mods/ModTek/lib"
cp "${WORK}/probe-out/BhProbe.dll" "${WORK}/probe-out/BhDependency.dll" "${GAME}/Mods/ModTek/lib/"
if [ "${MAC}" = 1 ]; then
  cc -std=c11 -Wall -Wextra -Werror "${HERE}/host.c" -o "${HOST}"
else
  cc -std=gnu11 -Wall -Wextra -Werror "${HERE}/host.c" -o "${HOST}" -ldl
fi

printf '[General]\nenabled=true\ntarget_assembly=Mods\\ModTek\\lib\\BhProbe.dll\n[CoreCLR]\ntpa_allowlist=System.Private.CoreLib.dll,netstandard.dll,mscorlib.dll,System.*,Microsoft.*\n' > "${GAME}/battlehinge_config.ini"
LOG="${GAME}/battlehinge.log"
fail() {
  echo "REAL RUNTIME RESULT: FAIL ($1)" >&2
  exit 1
}
RC=0
if [ "${MAC}" = 1 ]; then
  OUTPUT="$(DYLD_INSERT_LIBRARIES="${BH_LIB}" DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "${HOST}" "${RUNTIME_DIR}" "${CORECLR_PATH}" "${MANAGED}")" || RC=$?
else
  OUTPUT="$(LD_PRELOAD="${BH_LIB}" DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 "${HOST}" "${RUNTIME_DIR}" "${CORECLR_PATH}" "${MANAGED}")" || RC=$?
fi

echo "${OUTPUT}"
if [ -f "${LOG}" ]; then cat "${LOG}"; fi
[ "${RC}" = 0 ] || fail "host exited ${RC}"
[ -f "${LOG}" ] || fail "missing loader log"
grep -Fq "APP_PATHS: original=[${MANAGED}] effective=[]" "${LOG}" || fail "APP_PATHS was not emptied"
grep -Fq "${GAME}/Mods/ModTek/lib/BhProbe.dll]" "${LOG}" || fail "target assembly was not added to TPA"
grep -q "Doorstop.Entrypoint.Start: create_delegate rc=0x00000000" "${LOG}" || fail "the fixed entry point was not invoked"
grep -q "posix coreclr: entry point returned" "${LOG}" || fail "the loader did not run its target"
[ "${OUTPUT}" = "loaded=2" ] || fail "expected loaded=2"

echo "REAL RUNTIME RESULT: PASS"
