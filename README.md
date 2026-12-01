# sunxi-cedrus-h616-enc

Mainline Linux 6.12+ **hardware H.264 video encoder** (`V4L2 M2M stateful`, `NV12 -> H264`) for **Allwinner H616 / H618** SoCs (tested on **Orange Pi Zero 3**, Linux `6.12.23-sunxi64`), built on top of Bootlin's experimental [`cedrus/h264-encoding`](https://github.com/bootlin/linux/tree/cedrus/h264-encoding) branch while preserving backwards compatibility with V3/V3s/S3 via `struct cedrus_variant`.

## Silicon-Verified Results (Orange Pi Zero 3 / Allwinner H618, Linux 6.12.23)

Tested with `tests/stress_enc.c` (150 moving frames, forced mid-stream keyframes, and close/reopen/resize cycles) and verified with `ffmpeg -v error -i <stream> -f null -` (**0 decode errors**):

| Resolution | Frames | Avg Hardware Encode Time | Throughput | FFmpeg Decode |
| :--- | :---: | :---: | :---: | :---: |
| `1920x1080` (`1920x1088`) | 60 (moving + forced IDR) | **6.87 ms/frame** | **145.6 FPS** | 0 errors |
| `1904x1072` (Gliff headless) | 30 (moving + forced IDR) | **6.72 ms/frame** | **148.9 FPS** | 0 errors |
| `1280x720` | 20 (moving) | **3.06 ms/frame** | **326.8 FPS** | 0 errors |
| End-to-end Gliff remote desktop | live desktop stream | `video=GPU->GPU` | smooth | clean |

Hardware H.264 stateless decoding (`/dev/video0`, tested via GStreamer `v4l2slh264dec`) continues to work alongside encoding (`/dev/video1`).

## Key H616 / H618 Fixes (vs. Bootlin `cedrus/h264-encoding`)

All changes are also available as a single unified patch in [`h616-h618-cedrus-h264-enc.patch`](h616-h618-cedrus-h264-enc.patch):

1. **H616/H618 variant (`allwinner,sun50i-h616-video-engine`):** enabled `CEDRUS_CAPABILITY_H264_ENC` with variant-driven `enc_addr_shift = 8` and `enc_size_8px = true` (leaving V3/V3s/S3 unchanged).
2. **32-bit DMA mask:** `dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32))` so buffers on 4 GiB boards never land above 32-bit VE registers.
3. **`VE_MODE_REG` (`+0x000`):** explicitly sets `VE_MODE_REC_WR_MODE_2MB | VE_MODE_DDR_MODE_BW_128 | VE_MODE_ENC_ENABLE | VE_MODE_ENC_ISP_ENABLE | VE_MODE_DEC_DISABLED`, clearing reset-default `VE_MODE_RAMPD` bits.
4. **256-byte address units on AVC output-side DMA registers:** applies `addr >> dev->enc_addr_shift` (`>> 8`) to `+0xB60..+0xBC4` and `+0xB80/+0xB84`, while keeping ENCPP input addresses (`+0xA78/+0xA7C`) as full 32-bit byte addresses.
5. **8-pixel dimension units:** writes `width_mbs * 2` and `height_mbs * 2` to `+0xA00`, `+0xA2C`, and `+0xB00`.
6. **Hardware EPTB & 8x8 transform disable:** sets `VE_ENC_AVC_PARA0_EPTB_DIS` only around `0x00000001` Annex-B start codes (keeping emulation prevention active for SPS/PPS/slice RBSP), and sets `BIT(27)` (`8X8_TRANS_DIS`) in `+0xB08` for Baseline/Main profiles.
7. **Auxiliary DMA buffers for inter-frame P-frames:** allocates and programs real DMA buffers for `+0xB60` (`mv_buf`), `+0xBC4` (`deblk`), and `+0xB9C` (`aux_b9c`), preventing DMA hangs during motion.
8. **Linux 6.12 `rmmod` teardown fix:** unregisters `video_device` before media entities in `cedrus_proc_v4l2_cleanup()` to avoid double entity unregistration.

## Build & Test

### Arch Linux ARM / Omarchy (DKMS package)
```bash
git clone https://github.com/Klebiano/sunxi-cedrus-h616-enc.git
cd sunxi-cedrus-h616-enc/pkgbuild
makepkg -si
```

### Out-of-tree build
```bash
cd driver
make KDIR=/lib/modules/$(uname -r)/build -j$(nproc)
sudo rmmod sunxi_cedrus 2>/dev/null || true
sudo insmod sunxi-cedrus.ko
v4l2-ctl --list-devices
```

### Stress test (150 moving frames + resize cycles)
```bash
gcc -O2 tests/stress_enc.c -o tests/stress_enc
./tests/stress_enc /dev/video1
ffmpeg -v error -i /tmp/stress_1080p.h264 -f null -
```

## License

GPL-2.0-only (matching Linux kernel `drivers/staging/media/sunxi/cedrus/`).
