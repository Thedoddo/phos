#include "libphos.h"

// Define a simple struct for the header
typedef struct __attribute__((packed)) {
    char magic[2];
    uint16_t width;
    uint16_t height;
    uint16_t fps;
    uint16_t num_frames;
} BA_Header;

typedef struct {
    int fd;
    uint8_t buf[8192];
    int pos;
    int len;
} Reader;

static int r_getc(Reader *r) {
    if (r->pos >= r->len) {
        r->len = fs_read(r->fd, r->buf, sizeof(r->buf));
        r->pos = 0;
        if (r->len <= 0) return -1;
    }
    return r->buf[r->pos++];
}

static uint32_t char_to_color(char c) {
    switch(c) {
        case '@': return 0xFF000000;
        case '%': return 0xFF222222;
        case '#': return 0xFF444444;
        case '*': return 0xFF666666;
        case '+': return 0xFF888888;
        case '=': return 0xFFAAAAAA;
        case '-': return 0xFFCCCCCC;
        case ':': return 0xFFDDDDDD;
        case '.': return 0xFFEEEEEE;
        case ' ': return 0xFFFFFFFF;
        default:  return 0xFF000000;
    }
}

int main(void) {
    // Reserve fd 0, 1, 2
    int d0 = fs_open("badapple.bin");
    int d1 = fs_open("badapple.bin");
    int d2 = fs_open("badapple.bin");

    int fd = fs_open("badapple.bin");

    if (d0 >= 0) fs_close(d0);
    if (d1 >= 0) fs_close(d1);
    if (d2 >= 0) fs_close(d2);

    if (fd < 0) {
        printf("Failed to open badapple.bin\n");
        return 1;
    }

    BA_Header hdr;
    if (fs_read(fd, &hdr, sizeof(hdr)) != sizeof(hdr)) {
        printf("Failed to read header\n");
        fs_close(fd);
        return 1;
    }

    if (hdr.magic[0] != 'B' || hdr.magic[1] != 'A') {
        printf("Invalid magic: %c%c\n", hdr.magic[0], hdr.magic[1]);
        fs_close(fd);
        return 1;
    }

    printf("Bad Apple: %dx%d, %d FPS, %d frames\n", hdr.width, hdr.height, hdr.fps, hdr.num_frames);

    int scale_w = 6;
    int scale_h = 6;
    int win_w = hdr.width * scale_w;
    int win_h = hdr.height * scale_h;

    long win_id = wm_create(100, 100, win_w, win_h, "Bad Apple!");
    if (win_id < 0) {
        printf("Failed to create window\n");
        fs_close(fd);
        return 1;
    }

    wm_buf_t buf;
    if (wm_get_buf(win_id, &buf) < 0 || !buf.pixels) {
        printf("Failed to get window buffer\n");
        wm_destroy(win_id);
        fs_close(fd);
        return 1;
    }

    uint32_t *dbuf = malloc(buf.w * buf.h * sizeof(uint32_t));
    if (!dbuf) {
        printf("Failed to allocate double buffer\n");
        wm_destroy(win_id);
        fs_close(fd);
        return 1;
    }

    // Allocate a buffer for the frame
    int frame_size = hdr.width * hdr.height;
    char *frame = malloc(frame_size + 1);
    if (!frame) {
        printf("Failed to allocate frame buffer\n");
        free(dbuf);
        wm_destroy(win_id);
        fs_close(fd);
        return 1;
    }
    frame[frame_size] = '\0';

    uint64_t ticks_per_frame = 100 / hdr.fps;
    if (ticks_per_frame == 0) ticks_per_frame = 1;

    uint64_t start_time = get_ticks();
    int current_frame = 0;

    Reader r;
    r.fd = fd;
    r.pos = 0;
    r.len = 0;

    while (current_frame < hdr.num_frames) {
        uint64_t now = get_ticks();
        if (now - start_time >= ticks_per_frame) {
            start_time += ticks_per_frame;

            // Handle window events so it can be dragged
            wm_event_t ev;
            while (wm_poll(&ev)) {}

            // Decode one frame
            int decoded = 0;
            while (decoded < frame_size) {
                int count = r_getc(&r);
                if (count < 0) break;
                int c = r_getc(&r);
                if (c < 0) break;

                for (int i = 0; i < count && decoded < frame_size; i++) {
                    frame[decoded++] = (char)c;
                }
            }

            if (decoded < frame_size) {
                break; // EOF or error
            }

            // Draw to double buffer
            for (int y = 0; y < hdr.height; y++) {
                for (int x = 0; x < hdr.width; x++) {
                    char c = frame[y * hdr.width + x];
                    uint32_t color = char_to_color(c);
                    
                    int p_x = x * scale_w;
                    int p_y = y * scale_h;
                    
                    for (int dy = 0; dy < scale_h; dy++) {
                        uint32_t *dst = dbuf + ((p_y + dy) * buf.w) + p_x;
                        for (int dx = 0; dx < scale_w; dx++) {
                            dst[dx] = color;
                        }
                    }
                }
            }

            // Copy to real window buffer
            memcpy(buf.pixels, dbuf, buf.w * buf.h * sizeof(uint32_t));
            wm_present(win_id);
            current_frame++;
        } else {
            sleep_ticks(1);
        }
    }

    printf("\nFinished playing!\n");
    free(frame);
    free(dbuf);
    fs_close(fd);
    wm_destroy(win_id);
    return 0;
}
