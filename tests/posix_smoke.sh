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

cat > "${TMP_GAME}/doorstop_config.ini" << 'EOF'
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

run_preloaded() {
  local mode="$1"
  local extra_enabled="$2"
  local log_file="${TMP_GAME}/bh-${mode}.log"
  if [ "${OS_NAME}" = "Darwin" ]; then
    if ! BH_GAME_DIR="${TMP_GAME}" \
      BH_LOG_PATH="${log_file}" \
      DOORSTOP_ENABLED="${extra_enabled}" \
      DYLD_INSERT_LIBRARIES="${BH_LIB}" \
      "${MOCK_HOST}" "${MOCK_RT}" "${mode}" "${TMP_GAME}"; then
      cat "${log_file}" >&2 || true
      exit 1
    fi
  else
    if ! BH_GAME_DIR="${TMP_GAME}" \
      BH_LOG_PATH="${log_file}" \
      DOORSTOP_ENABLED="${extra_enabled}" \
      LD_PRELOAD="${BH_LIB}" \
      "${MOCK_HOST}" "${MOCK_RT}" "${mode}" "${TMP_GAME}"; then
      cat "${log_file}" >&2 || true
      exit 1
    fi
  fi
}

printf 'mock\0002018.4.2f1_d6fb3630ea75\000end' > "${TMP_GAME}/${PLAYER_BIN}"
run_preloaded mono 1
grep -q "posix unity version=2018.4.2f1" "${TMP_GAME}/bh-mono.log"
grep -q "posix dlsym: wrapped mono_jit_init_version" "${TMP_GAME}/bh-mono.log"

printf '2018.3.0a1\0007000.0.0a23_44b2333ec962\000end' > "${TMP_GAME}/${PLAYER_BIN}"
run_preloaded coreclr 1
grep -q "posix unity version=7000.0.0a23" "${TMP_GAME}/bh-coreclr.log"
grep -q "posix dlsym: wrapped coreclr_initialize" "${TMP_GAME}/bh-coreclr.log"
grep -q "coreclr TPA:" "${TMP_GAME}/bh-coreclr.log"
grep -q "AssembliesShimmed/Assembly-CSharp.dll" "${TMP_GAME}/bh-coreclr.log"

run_preloaded disabled 0
grep -q "mods off" "${TMP_GAME}/bh-disabled.log"

echo "POSIX SMOKE RESULT: PASS"
