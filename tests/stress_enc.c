#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static int xioctl(int fd, unsigned long req, void *arg) {
    int r;
    do { r = ioctl(fd, req, arg); } while (r == -1 && errno == EINTR);
    return r;
}

static void set_ctrl(int fd, uint32_t id, int32_t val) {
    struct v4l2_control c = { .id = id, .value = val };
    xioctl(fd, VIDIOC_S_CTRL, &c);
}

/* Draws an animated moving colorful box on a known color-bar background in NV12 */
static void draw_animated_nv12(uint8_t *buf, int w, int h, int stride, int frame_idx) {
    uint8_t *y_plane = buf;
    uint8_t *uv_plane = buf + stride * h;

    /* 4 vertical color bars: gray, yellow, magenta, blue */
    static const uint8_t bar_y[4] = { 102, 180, 74, 30 };
    static const uint8_t bar_u[4] = { 128, 30, 195, 220 };
    static const uint8_t bar_v[4] = { 128, 138, 195, 115 };

    int box_x = (frame_idx * 23) % (w - 200);
    int box_y = (frame_idx * 13) % (h - 160);

    for (int y = 0; y < h; y++) {
        uint8_t *row = y_plane + y * stride;
        int in_y = (y >= box_y && y < box_y + 160);
        for (int x = 0; x < w; x++) {
            int bar = (x * 4) / w;
            if (bar > 3) bar = 3;
            uint8_t yv = bar_y[bar];
            if (in_y && x >= box_x && x < box_x + 200) {
                yv = (uint8_t)(40 + ((x + y + frame_idx * 7) & 0x7f));
            }
            row[x] = yv;
        }
    }
    for (int cy = 0; cy < h / 2; cy++) {
        uint8_t *row = uv_plane + cy * stride;
        int in_y = (cy * 2 >= box_y && cy * 2 < box_y + 160);
        for (int cx = 0; cx < w / 2; cx++) {
            int bar = (cx * 2 * 4) / w;
            if (bar > 3) bar = 3;
            uint8_t u = bar_u[bar], v = bar_v[bar];
            if (in_y && cx * 2 >= box_x && cx * 2 < box_x + 200) {
                u = (uint8_t)(80 + ((frame_idx * 5) & 0x7f));
                v = (uint8_t)(200 - ((frame_idx * 3) & 0x7f));
            }
            row[cx * 2] = u;
            row[cx * 2 + 1] = v;
        }
    }
}

static int run_session(const char *dev, int w, int h, int frames, int force_kf_at, const char *out_path) {
    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror("open"); return 1; }

    struct v4l2_format out_fmt = {0};
    out_fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT;
    out_fmt.fmt.pix.width = w;
    out_fmt.fmt.pix.height = h;
    out_fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_NV12;
    out_fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(fd, VIDIOC_S_FMT, &out_fmt) < 0) { perror("S_FMT OUTPUT"); close(fd); return 1; }

    int stride = out_fmt.fmt.pix.bytesperline ? out_fmt.fmt.pix.bytesperline : w;
    int aw = out_fmt.fmt.pix.width, ah = out_fmt.fmt.pix.height;
    int nv12_size = stride * ah + stride * (ah / 2);

    struct v4l2_format cap_fmt = {0};
    cap_fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    cap_fmt.fmt.pix.width = aw;
    cap_fmt.fmt.pix.height = ah;
    cap_fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_H264;
    cap_fmt.fmt.pix.field = V4L2_FIELD_NONE;
    cap_fmt.fmt.pix.sizeimage = 2 * 1024 * 1024;
    if (xioctl(fd, VIDIOC_S_FMT, &cap_fmt) < 0) { perror("S_FMT CAPTURE"); close(fd); return 1; }

    set_ctrl(fd, V4L2_CID_MPEG_VIDEO_PREPEND_SPSPPS_TO_IDR, 1);
    set_ctrl(fd, V4L2_CID_MPEG_VIDEO_H264_PROFILE, V4L2_MPEG_VIDEO_H264_PROFILE_MAIN);
    set_ctrl(fd, V4L2_CID_MPEG_VIDEO_H264_ENTROPY_MODE, V4L2_MPEG_VIDEO_H264_ENTROPY_MODE_CABAC);
    set_ctrl(fd, V4L2_CID_MPEG_VIDEO_H264_I_FRAME_QP, 26);
    set_ctrl(fd, V4L2_CID_MPEG_VIDEO_H264_P_FRAME_QP, 28);
    set_ctrl(fd, V4L2_CID_MPEG_VIDEO_GOP_SIZE, 120);

    struct v4l2_requestbuffers req = { .count = 2, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP };
    if (xioctl(fd, VIDIOC_REQBUFS, &req) < 0) { perror("REQBUFS OUT"); close(fd); return 1; }
    void *out_ptr[2]; size_t out_len[2];
    for (int i = 0; i < 2; i++) {
        struct v4l2_buffer b = { .index = i, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP };
        if (xioctl(fd, VIDIOC_QUERYBUF, &b) < 0) { perror("QUERYBUF OUT"); close(fd); return 1; }
        out_len[i] = b.length;
        out_ptr[i] = mmap(NULL, b.length, PROT_READ|PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (out_ptr[i] == MAP_FAILED) { perror("mmap OUT"); close(fd); return 1; }
    }

    struct v4l2_requestbuffers creq = { .count = 2, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
    if (xioctl(fd, VIDIOC_REQBUFS, &creq) < 0) { perror("REQBUFS CAP"); close(fd); return 1; }
    void *cap_ptr[2]; size_t cap_len[2];
    for (int i = 0; i < 2; i++) {
        struct v4l2_buffer b = { .index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
        if (xioctl(fd, VIDIOC_QUERYBUF, &b) < 0) { perror("QUERYBUF CAP"); close(fd); return 1; }
        cap_len[i] = b.length;
        cap_ptr[i] = mmap(NULL, b.length, PROT_READ|PROT_WRITE, MAP_SHARED, fd, b.m.offset);
        if (cap_ptr[i] == MAP_FAILED) { perror("mmap CAP"); close(fd); return 1; }
    }

    int ot = V4L2_BUF_TYPE_VIDEO_OUTPUT, ct = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(fd, VIDIOC_STREAMON, &ot) < 0) { perror("STREAMON OUT"); close(fd); return 1; }
    if (xioctl(fd, VIDIOC_STREAMON, &ct) < 0) { perror("STREAMON CAP"); close(fd); return 1; }

    FILE *out = out_path ? fopen(out_path, "wb") : NULL;
    struct timespec t0, t1;
    double total_enc_ms = 0;
    size_t total_bytes = 0;
    int keyframes = 0;

    for (int f = 0; f < frames; f++) {
        int idx = f & 1;
        if (force_kf_at > 0 && f == force_kf_at) {
            set_ctrl(fd, V4L2_CID_MPEG_VIDEO_FORCE_KEY_FRAME, 1);
        }
        draw_animated_nv12((uint8_t *)out_ptr[idx], aw, ah, stride, f);

        struct v4l2_buffer ob = { .index = idx, .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP, .bytesused = nv12_size };
        struct v4l2_buffer cb = { .index = idx, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };

        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (xioctl(fd, VIDIOC_QBUF, &ob) < 0) { perror("QBUF OUT"); return 1; }
        if (xioctl(fd, VIDIOC_QBUF, &cb) < 0) { perror("QBUF CAP"); return 1; }

        struct v4l2_buffer dqo = { .type = V4L2_BUF_TYPE_VIDEO_OUTPUT, .memory = V4L2_MEMORY_MMAP };
        struct v4l2_buffer dqc = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
        if (xioctl(fd, VIDIOC_DQBUF, &dqo) < 0) { perror("DQBUF OUT"); return 1; }
        if (xioctl(fd, VIDIOC_DQBUF, &dqc) < 0) { perror("DQBUF CAP"); return 1; }
        clock_gettime(CLOCK_MONOTONIC, &t1);

        double ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;
        total_enc_ms += ms;
        total_bytes += dqc.bytesused;
        if (dqc.flags & V4L2_BUF_FLAG_KEYFRAME) keyframes++;
        if (out && dqc.bytesused > 0) fwrite(cap_ptr[dqc.index], 1, dqc.bytesused, out);
    }

    if (out) fclose(out);
    xioctl(fd, VIDIOC_STREAMOFF, &ot);
    xioctl(fd, VIDIOC_STREAMOFF, &ct);
    for (int i = 0; i < 2; i++) { munmap(out_ptr[i], out_len[i]); munmap(cap_ptr[i], cap_len[i]); }
    close(fd);

    printf("OK %dx%d: %d frames (%d keyframes), total=%zu bytes, avg=%.2f ms/frame (%.1f FPS)\n",
           aw, ah, frames, keyframes, total_bytes, total_enc_ms / frames, (frames * 1000.0) / total_enc_ms);
    return 0;
}

int main(int argc, char **argv) {
    const char *dev = argc > 1 ? argv[1] : "/dev/video1";
    printf("=== TEST 1: 60 moving frames 1920x1080 + forced keyframe at 30 ===\n");
    if (run_session(dev, 1920, 1080, 60, 30, "/tmp/stress_1080p.h264")) return 1;
    printf("=== TEST 2: 30 moving frames 1904x1072 (exact Gliff headless size) ===\n");
    if (run_session(dev, 1904, 1072, 30, 15, "/tmp/stress_1904x1072.h264")) return 1;
    printf("=== TEST 3: Resize cycle 1280x720 -> 1904x1072 -> 1920x1080 ===\n");
    if (run_session(dev, 1280, 720, 20, -1, "/tmp/stress_720p.h264")) return 1;
    if (run_session(dev, 1904, 1072, 20, -1, NULL)) return 1;
    if (run_session(dev, 1920, 1080, 20, -1, NULL)) return 1;
    printf("ALL HARDWARE ENCODER STRESS TESTS PASSED!\n");
    return 0;
}
