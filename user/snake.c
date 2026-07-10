#include "libphos.h"

#define GRID_W 20
#define GRID_H 20
#define CELL_SIZE 20
#define MAX_SNAKE (GRID_W * GRID_H)

typedef struct {
    int x, y;
} point_t;

static point_t snake[MAX_SNAKE];
static int snake_len = 3;
static int dx = 1, dy = 0;
static point_t apple;
static int game_over = 0;
static unsigned int lcg_seed = 12345;

static int rand_int(int max) {
    lcg_seed = (lcg_seed * 1103515245 + 12345) & 0x7FFFFFFF;
    return lcg_seed % max;
}

static void spawn_apple(void) {
    int valid = 0;
    while (!valid) {
        apple.x = rand_int(GRID_W);
        apple.y = rand_int(GRID_H);
        valid = 1;
        for (int i = 0; i < snake_len; i++) {
            if (snake[i].x == apple.x && snake[i].y == apple.y) {
                valid = 0;
                break;
            }
        }
    }
}

static void draw_rect(wm_buf_t *buf, int x, int y, int w, int h, uint32_t color) {
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int px = x + i;
            int py = y + j;
            if (px >= 0 && px < buf->w && py >= 0 && py < buf->h) {
                buf->pixels[py * buf->w + px] = color;
            }
        }
    }
}

static void render(wm_buf_t *buf) {
    /* Clear background (dark grey) */
    for (int i = 0; i < buf->w * buf->h; i++) {
        buf->pixels[i] = 0xFF11111B; 
    }

    /* Draw apple (red) */
    draw_rect(buf, apple.x * CELL_SIZE + 1, apple.y * CELL_SIZE + 1, CELL_SIZE - 2, CELL_SIZE - 2, 0xFFF38BA8);

    /* Draw snake */
    for (int i = 0; i < snake_len; i++) {
        uint32_t color = (i == 0) ? 0xFFA6E3A1 : 0xFF94E2D5; /* Head is green, body is teal */
        if (game_over) color = 0xFF6C7086; /* Grey out if dead */
        draw_rect(buf, snake[i].x * CELL_SIZE + 1, snake[i].y * CELL_SIZE + 1, CELL_SIZE - 2, CELL_SIZE - 2, color);
    }
}

int main(void) {
    long win = wm_create(100, 100, GRID_W * CELL_SIZE, GRID_H * CELL_SIZE, "Snake");
    if (win < 0) exit(1);

    wm_buf_t buf;
    if (wm_get_buf(win, &buf) < 0) exit(1);

    lcg_seed = (unsigned int)get_ticks();
    
    snake[0].x = GRID_W / 2;
    snake[0].y = GRID_H / 2;
    snake[1].x = snake[0].x - 1;
    snake[1].y = snake[0].y;
    snake[2].x = snake[0].x - 2;
    snake[2].y = snake[0].y;
    
    spawn_apple();

    long last_update = get_ticks();
    int next_dx = dx, next_dy = dy;

    while (1) {
        wm_event_t ev;
        while (wm_poll(&ev)) {
            if (ev.type == WM_EVENT_KEY) {
                if ((ev.key == 0x01 || ev.key == 'w' || ev.key == 'W') && dy == 0) { next_dx = 0; next_dy = -1; }
                if ((ev.key == 0x02 || ev.key == 's' || ev.key == 'S') && dy == 0) { next_dx = 0; next_dy = 1; }
                if ((ev.key == 0x03 || ev.key == 'a' || ev.key == 'A') && dx == 0) { next_dx = -1; next_dy = 0; }
                if ((ev.key == 0x04 || ev.key == 'd' || ev.key == 'D') && dx == 0) { next_dx = 1; next_dy = 0; }
                if (ev.key == 0x1B) { /* ESC to exit */
                    exit(0);
                }
                if (ev.key == '\n' || ev.key == ' ') {
                    if (game_over) {
                        game_over = 0;
                        snake_len = 3;
                        dx = 1; dy = 0;
                        next_dx = 1; next_dy = 0;
                        snake[0].x = GRID_W / 2;
                        snake[0].y = GRID_H / 2;
                        snake[1].x = snake[0].x - 1;
                        snake[1].y = snake[0].y;
                        snake[2].x = snake[0].x - 2;
                        snake[2].y = snake[0].y;
                        spawn_apple();
                    }
                }
            }
        }

        long now = get_ticks();
        if (!game_over && (now - last_update) >= 10) { /* 100ms per step */
            last_update = now;
            dx = next_dx;
            dy = next_dy;

            int nx = snake[0].x + dx;
            int ny = snake[0].y + dy;

            /* Check walls */
            if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) {
                game_over = 1;
            }

            /* Check self collision */
            for (int i = 0; i < snake_len; i++) {
                if (nx == snake[i].x && ny == snake[i].y) {
                    game_over = 1;
                }
            }

            if (!game_over) {
                /* Move body */
                for (int i = snake_len - 1; i > 0; i--) {
                    snake[i] = snake[i - 1];
                }
                snake[0].x = nx;
                snake[0].y = ny;

                /* Eat apple */
                if (nx == apple.x && ny == apple.y) {
                    if (snake_len < MAX_SNAKE) {
                        snake[snake_len] = snake[snake_len - 1];
                        snake_len++;
                    }
                    spawn_apple();
                }
            }
        }

        render(&buf);
        wm_present(win);
        
        /* Yield to prevent spinning at 100% CPU */
        sleep_ticks(1);
    }

    return 0;
}
