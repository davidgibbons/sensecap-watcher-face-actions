#!/usr/bin/env bash
# Build the sscma_face Himax firmware for the SenseCAP Watcher.
#
#   himax/build.sh                     build and generate output.img
#   himax/build.sh --flash <port>      also flash the image and both face models
#
# <port> is the Watcher's Himax USB serial port (/dev/cu.usbmodem*), not the ESP32 one.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TP="$ROOT/third_party"
SDK="$TP/sscma-example-we2"
FACE="$TP/grove-vision-face-embedding"
TOOLCHAIN="$ROOT/tools/arm-gnu-toolchain-13.2.Rel1-darwin-arm64-arm-none-eabi"

# Pinned upstream commits this firmware was built and checked against.
SDK_REV=3ac4e9f557f09fbe4e62806c2a19b5e8a23a9a70          # Seeed-Studio/sscma-example-we2 1.0.x
SSCMA_REV=ff48a1c028b650842549b0c00b6fe4903d8a05fc        # Seeed-Studio/SSCMA-Micro 1.0.x
FACE_REV=9c285ee38807dca9ef8355459789bc7bee275660         # Seeed-Solution/grove-vision-face-embedding

fetch() {  # fetch <dir> <url> <rev>
    [ -e "$1/.git" ] && return
    git init -q "$1"
    git -C "$1" fetch -q --depth 1 "$2" "$3"
    git -C "$1" checkout -q FETCH_HEAD
}

FLASH_PORT=""
if [ "${1:-}" = "--flash" ]; then
    FLASH_PORT="${2:?usage: build.sh --flash <port>}"
fi

command -v gmake >/dev/null || { echo "need GNU make 4: brew install make"; exit 1; }
if [ ! -x "$TOOLCHAIN/bin/arm-none-eabi-gcc" ]; then
    mkdir -p "$ROOT/tools"
    curl -sSL https://developer.arm.com/-/media/Files/downloads/gnu/13.2.rel1/binrel/arm-gnu-toolchain-13.2.rel1-darwin-arm64-arm-none-eabi.tar.xz \
        | tar -xJ -C "$ROOT/tools"
fi

fetch "$SDK" https://github.com/Seeed-Studio/sscma-example-we2 "$SDK_REV"
fetch "$SDK/EPII_CM55M_APP_S/library/sscma_micro" https://github.com/Seeed-Studio/SSCMA-Micro "$SSCMA_REV"
fetch "$FACE" https://github.com/Seeed-Solution/grove-vision-face-embedding "$FACE_REV"
# Files used unchanged from the pinned SDK are copied in rather than kept in this repo.
APPS="$SDK/EPII_CM55M_APP_S/app/scenario_app"
mkdir -p "$ROOT/himax/sscma_face/linker"
for f in sscma/{freertos_app.c,hardfault_handler.c,sscma.h,drv_user_defined.mk,linker/watcher.ld} \
         tflm_face_embedding/{face_alignment.c,face_alignment.h,scrfd_postprocessing.cc,scrfd_postprocessing.h,scrfd_types.h}; do
    cp "$APPS/$f" "$ROOT/himax/sscma_face/${f#*/}"
done
ln -sfn "$ROOT/himax/sscma_face" "$SDK/EPII_CM55M_APP_S/app/scenario_app/sscma_face"

export PATH="$TOOLCHAIN/bin:$PATH"
cd "$SDK/EPII_CM55M_APP_S"
gmake APP_TYPE=sscma_face TARGET=SENSECAP_WATCHER -j"$(sysctl -n hw.ncpu)" >"$ROOT/himax/build.log" 2>&1 \
    || { grep -E ': error|undefined reference' "$ROOT/himax/build.log"; echo "build failed, see himax/build.log"; exit 1; }
grep -A2 "Memory region" "$ROOT/himax/build.log" || true

cd "$SDK/we2_image_gen_local"
cp "$SDK/EPII_CM55M_APP_S/obj_epii_evb_icv30_bdv10/gnu_epii_evb_WLCSP65/EPII_CM55M_gnu_epii_evb_WLCSP65_s.elf" input_case1_secboot/
./we2_local_image_gen_macOS_arm64 project_case1_blp_wlcsp.json >/dev/null
IMG="$SDK/we2_image_gen_local/output_case1_sec_wlcsp/output.img"
echo "image: $IMG ($(stat -f %z "$IMG") bytes)"

[ -z "$FLASH_PORT" ] && exit 0
# Addresses must match FACE_*_FLASH_OFFSET in himax/sscma_face/face_pipeline.h.
uv run --with-requirements "$SDK/xmodem/requirements.txt" python "$SDK/xmodem/xmodem_send.py" \
    --port="$FLASH_PORT" --baudrate=921600 --protocol=xmodem --file="$IMG" \
    --model="$FACE/scrfd/models/scrfd_500m_kps_int8_vela.tflite 0x400000 0x00000" \
    --model="$FACE/qat_distill_v2_relu6_128d/model_128d.int8_vela.tflite 0x510000 0x00000"
