#!/usr/bin/env bash
set -eu

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd -P)"
BUILD_DIR="${REPO_ROOT}/build/posix"
OS_NAME="$(uname -s)"

if [ "${OS_NAME}" = "Darwin" ]; then
  BH_LIB="${BUILD_DIR}/libbattlehinge.dylib"
  MOCK_RT="${BUILD_DIR}/libmockruntime.dylib"
  PLAYER_BIN="UnityPlayer.dylib"
  ARCHS="$(lipo -archs "${BH_LIB}")"
  echo "macOS lipo -archs: ${ARCHS}"
  case " ${ARCHS} " in
    *" arm64 "*) ;;
    *) echo "FAIL: missing arm64 slice in ${BH_LIB}" >&2; exit 1 ;;
  esac
  case " ${ARCHS} " in
    *" x86_64 "*) ;;
    *) echo "FAIL: missing x86_64 slice in ${BH_LIB}" >&2; exit 1 ;;
  esac
else
  BH_LIB="${BUILD_DIR}/libbattlehinge.so"
  MOCK_RT="${BUILD_DIR}/libmockruntime.so"
  PLAYER_BIN="UnityPlayer.so"
  if command -v readelf >/dev/null 2>&1; then
    readelf -d "${BH_LIB}" | grep -E 'NEEDED|SONAME' || true
  fi
fi

MOCK_HOST="${BUILD_DIR}/posix_mock_host"
test -f "${BH_LIB}"
test -f "${MOCK_RT}"
test -x "${MOCK_HOST}"

bash -n "${REPO_ROOT}/scripts/run.sh"
echo "PASS	run.sh-syntax"

TMP_GAME="$(mktemp -d)"
trap 'rm -rf "${TMP_GAME}"' EXIT

mkdir -p \
  "${TMP_GAME}/Managed" \
  "${TMP_GAME}/Mods/ModTek/lib/u2018/fallback" \
  "${TMP_GAME}/Mods/ModTek/lib/u7" \
  "${TMP_GAME}/Mods/.modtek/AssembliesShimmed"

: > "${TMP_GAME}/Mods/ModTek/lib/ModTek.Preloader.dll"
: > "${TMP_GAME}/Mods/ModTek/lib/u7/0Harmony.dll"
printf 'ORIG' > "${TMP_GAME}/Managed/Assembly-CSharp.dll"
printf 'BCL_ORIG' > "${TMP_GAME}/Managed/System.Runtime.dll"
: > "${TMP_GAME}/Managed/0Harmony.dll"
printf 'SHIMMED' > "${TMP_GAME}/Mods/.modtek/AssembliesShimmed/Assembly-CSharp.dll"
printf 'BCL_SHIMMED' > "${TMP_GAME}/Mods/.modtek/AssembliesShimmed/System.Runtime.dll"

# The old filename must not override the new configuration.
printf '[General]\nenabled=false\n' > "${TMP_GAME}/doorstop_config.ini"
cat > "${TMP_GAME}/battlehinge_config.ini" << 'EOF'
[General]
enabled=true
target_assembly=Mods\ModTek\lib\ModTek.Preloader.dll

[AssemblyPaths]
2018.override = Mods/ModTek/lib/u2018, Mods/ModTek/lib
2018.fallback = Mods/ModTek/lib/u2018/fallback
7000.override = Mods/ModTek/lib/u7, Mods/ModTek/lib
7000.fallback =

[UnityMono]
debug_enabled=true
debug_address=127.0.0.1:55555
debug_suspend=false

EOF

cp "${MOCK_HOST}" "${TMP_GAME}/posix_mock_host"
chmod +x "${TMP_GAME}/posix_mock_host"

run_preloaded() {
  local mode="$1"
  local log_file="${TMP_GAME}/battlehinge.log"
  rm -f "${log_file}"
  if [ "${OS_NAME}" = "Darwin" ]; then
    if ! MOCK_ASSEMBLY_PATH="${TMP_GAME}/${MOCK_MANAGED_DIR:-Managed}/Assembly-CSharp.dll" DYLD_INSERT_LIBRARIES="${BH_LIB}" \
      "${TMP_GAME}/posix_mock_host" "${MOCK_RT}" "${mode}" "${TMP_GAME}"; then
      cat "${log_file}" >&2 || true
      exit 1
    fi
  else
    if ! MOCK_ASSEMBLY_PATH="${TMP_GAME}/${MOCK_MANAGED_DIR:-Managed}/Assembly-CSharp.dll" LD_PRELOAD="${BH_LIB}" \
      "${TMP_GAME}/posix_mock_host" "${MOCK_RT}" "${mode}" "${TMP_GAME}"; then
      cat "${log_file}" >&2 || true
      exit 1
    fi
  fi
}

printf 'mock\0002018.4.2f1_d6fb3630ea75\000end' > "${TMP_GAME}/${PLAYER_BIN}"
run_preloaded mono
grep -q "posix unity version=2018.4.2f1" "${TMP_GAME}/battlehinge.log"
grep -q "posix dlsym: wrapped mono_jit_init_version" "${TMP_GAME}/battlehinge.log"
grep -q "mono: invoking Doorstop.Entrypoint.Start in " "${TMP_GAME}/battlehinge.log"

printf '2018.3.0a1\0007000.0.0a23_44b2333ec962\000end' > "${TMP_GAME}/${PLAYER_BIN}"
run_preloaded coreclr
grep -q "posix unity version=7000.0.0a23" "${TMP_GAME}/battlehinge.log"
grep -q "posix dlsym: wrapped coreclr_initialize" "${TMP_GAME}/battlehinge.log"
grep -Fq "posix coreclr_initialize APP_PATHS: original=[${TMP_GAME}/Managed] effective=[${TMP_GAME}/Mods/ModTek/lib/u7:${TMP_GAME}/Mods/ModTek/lib:${TMP_GAME}/Managed]" "${TMP_GAME}/battlehinge.log"
grep -Fq "posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[${TMP_GAME}/Managed/0Harmony.dll:${TMP_GAME}/runtime/System.Private.CoreLib.dll:${TMP_GAME}/Managed/System.Runtime.dll:${TMP_GAME}/Managed/Assembly-CSharp.dll] effective=[${TMP_GAME}/runtime/System.Private.CoreLib.dll]" "${TMP_GAME}/battlehinge.log"
grep -q "posix ModTek.Preloader Doorstop.Entrypoint.Start: create_delegate" "${TMP_GAME}/battlehinge.log"

run_preloaded coreclr-absent
grep -Fq "posix coreclr_initialize APP_PATHS: original=(absent) effective=(absent)" "${TMP_GAME}/battlehinge.log"
grep -Fq "posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=(absent) effective=(absent)" "${TMP_GAME}/battlehinge.log"
run_preloaded coreclr-null
grep -Fq "posix coreclr_initialize APP_PATHS: original=[(null)] effective=[${TMP_GAME}/Mods/ModTek/lib/u7:${TMP_GAME}/Mods/ModTek/lib]" "${TMP_GAME}/battlehinge.log"
grep -Fq "posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[(null)] effective=[(null)]" "${TMP_GAME}/battlehinge.log"
grep -Fq "coreclr TPA: null value; preserving original" "${TMP_GAME}/battlehinge.log"
run_preloaded coreclr-empty
grep -Fq "posix coreclr_initialize APP_PATHS: original=[] effective=[${TMP_GAME}/Mods/ModTek/lib/u7:${TMP_GAME}/Mods/ModTek/lib]" "${TMP_GAME}/battlehinge.log"
grep -Fq "posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[] effective=[]" "${TMP_GAME}/battlehinge.log"
run_preloaded coreclr-missing
grep -Fq "coreclr TPA: no allowlisted entries found; filtered list is empty" "${TMP_GAME}/battlehinge.log"
grep -Fq "posix coreclr_initialize TRUSTED_PLATFORM_ASSEMBLIES: original=[/runtime/Other.dll:/game/Assembly-CSharp.dll] effective=[]" "${TMP_GAME}/battlehinge.log"

# A macOS app keeps Managed in Data/, with a BattleTech_Data link for mods.
mv "${TMP_GAME}/Managed" "${TMP_GAME}/Data.Managed"
mkdir -p "${TMP_GAME}/Data"
mv "${TMP_GAME}/Data.Managed" "${TMP_GAME}/Data/Managed"
ln -s Data "${TMP_GAME}/BattleTech_Data"
MOCK_MANAGED_DIR="Data/Managed" run_preloaded coreclr
grep -Fq "managed=${TMP_GAME}/Data/Managed/" "${TMP_GAME}/battlehinge.log"
echo "PASS	macos-data-managed-with-BattleTech_Data-link"
rm "${TMP_GAME}/BattleTech_Data"
mv "${TMP_GAME}/Data/Managed" "${TMP_GAME}/Managed"

cat > "${TMP_GAME}/battlehinge_config.ini" << 'EOF'
[General]
enabled=false
EOF
run_preloaded disabled
grep -q "mods off" "${TMP_GAME}/battlehinge.log"

echo "POSIX SMOKE RESULT: PASS"
