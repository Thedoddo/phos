import math

sin_table = [int(math.sin(math.radians(i)) * 256) for i in range(360)]

code = """#include "libphos.h"

#define FP_SHIFT 8
#define FP_ONE (1 << FP_SHIFT)

static const int sin_table[360] = {
""" + ", ".join(map(str, sin_table)) + """
};

static int my_sin(int deg) {
    while (deg < 0) deg += 360;
    while (deg >= 360) deg -= 360;
    return sin_table[deg];
}

static int my_cos(int deg) {
    return my_sin(deg + 90);
}

// 3D vector
typedef struct {
    int x, y, z;
} vec3_t;

// Edges connecting vertices
typedef struct {
    int v0, v1;
} edge_t;

static vec3_t vertices[] = {
    {-100, -100, -100},
    { 100, -100, -100},
    { 100,  100, -100},
    {-100,  100, -100},
    {-100, -100,  100},
    { 100, -100,  100},
    { 100,  100,  100},
    {-100,  100,  100}
};

static edge_t edges[] = {
    {0,1}, {1,2}, {2,3}, {3,0},
    {4,5}, {5,6}, {6,7}, {7,4},
    {0,4}, {1,5}, {2,6}, {3,7}
};

static void draw_line(uint32_t *buf, int w, int h, int x0, int y0, int x1, int y1, uint32_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;

    while (1) {
        if (x0 >= 0 && x0 < w && y0 >= 0 && y0 < h) {
            buf[y0 * w + x0] = col;
        }
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

int main() {
    int win_w = 400;
    int win_h = 400;
    long win = wm_create(100, 100, win_w, win_h, "3D Wireframe Cube");
    if (win < 0) return -1;

    wm_buf_t buf;
    if (wm_get_buf(win, &buf) < 0) return -1;

    int angle_x = 0;
    int angle_y = 0;
    int angle_z = 0;

    wm_event_t ev;
    while (1) {
        while (wm_poll(&ev)) {
            if (ev.type == WM_EVENT_KEY && ev.key == 0x01) { // ESC
                wm_destroy(win);
                return 0;
            }
        }

        // Clear background to black
        px_fill_rect(buf.pixels, buf.w, 0, 0, buf.w, buf.h, 0xFF000000);

        int sinX = my_sin(angle_x); int cosX = my_cos(angle_x);
        int sinY = my_sin(angle_y); int cosY = my_cos(angle_y);
        int sinZ = my_sin(angle_z); int cosZ = my_cos(angle_z);

        // Project vertices
        int proj_x[8], proj_y[8];
        for (int i = 0; i < 8; i++) {
            int x = vertices[i].x;
            int y = vertices[i].y;
            int z = vertices[i].z;

            // Rotate X
            int y1 = (y * cosX - z * sinX) >> FP_SHIFT;
            int z1 = (y * sinX + z * cosX) >> FP_SHIFT;

            // Rotate Y
            int x2 = (x * cosY + z1 * sinY) >> FP_SHIFT;
            int z2 = (-x * sinY + z1 * cosY) >> FP_SHIFT;

            // Rotate Z
            int x3 = (x2 * cosZ - y1 * sinZ) >> FP_SHIFT;
            int y3 = (x2 * sinZ + y1 * cosZ) >> FP_SHIFT;

            // Basic perspective projection
            int dist = 300;
            int z_offset = z2 + dist;
            if (z_offset < 1) z_offset = 1;

            proj_x[i] = (x3 * 256) / z_offset + (buf.w / 2);
            proj_y[i] = (y3 * 256) / z_offset + (buf.h / 2);
        }

        // Draw edges
        for (int i = 0; i < 12; i++) {
            int v0 = edges[i].v0;
            int v1 = edges[i].v1;
            draw_line(buf.pixels, buf.w, buf.h, proj_x[v0], proj_y[v0], proj_x[v1], proj_y[v1], 0xFF00FF00); // Green lines
        }

        px_str(buf.pixels, buf.w, buf.h, 10, 10, "3D Wireframe Cube (Press ESC)", 1, 0xFFFFFFFF);

        wm_present(win);

        angle_x = (angle_x + 2) % 360;
        angle_y = (angle_y + 3) % 360;
        angle_z = (angle_z + 1) % 360;
        
        sleep_ticks(2); // 20ms delay
    }
    return 0;
}
"""

with open("user/wireframe.c", "w") as f:
    f.write(code)
