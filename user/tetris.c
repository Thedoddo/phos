#include "libphos.h"

#define COLS 10
#define ROWS 20
#define CELL_SIZE 20
#define MARGIN 10

#define WIN_W (COLS * CELL_SIZE + MARGIN * 3 + 120) // extra space for text
#define WIN_H (ROWS * CELL_SIZE + MARGIN * 2)

uint32_t colors[] = {
    0xFF181825, // 0: empty
    0xFF89B4FA, // 1: I (cyan-ish)
    0xFF89DCEB, // 2: J (blue-ish)
    0xFFF9E2AF, // 3: L (orange-ish)
    0xFFF38BA8, // 4: O (yellow-ish)
    0xFFA6E3A1, // 5: S (green-ish)
    0xFFCBA6F7, // 6: T (purple-ish)
    0xFFFAB387  // 7: Z (red-ish)
};

int board[ROWS][COLS];

// Shapes are defined in a 4x4 grid. 7 shapes, 4 rotations
char tetrominoes[7][4][16] = {
    // I
    {
        {0,0,0,0, 1,1,1,1, 0,0,0,0, 0,0,0,0},
        {0,0,1,0, 0,0,1,0, 0,0,1,0, 0,0,1,0},
        {0,0,0,0, 0,0,0,0, 1,1,1,1, 0,0,0,0},
        {0,1,0,0, 0,1,0,0, 0,1,0,0, 0,1,0,0}
    },
    // J
    {
        {1,0,0,0, 1,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,1,1,0, 0,1,0,0, 0,1,0,0, 0,0,0,0},
        {0,0,0,0, 1,1,1,0, 0,0,1,0, 0,0,0,0},
        {0,1,0,0, 0,1,0,0, 1,1,0,0, 0,0,0,0}
    },
    // L
    {
        {0,0,1,0, 1,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,1,0,0, 0,1,0,0, 0,1,1,0, 0,0,0,0},
        {0,0,0,0, 1,1,1,0, 1,0,0,0, 0,0,0,0},
        {1,1,0,0, 0,1,0,0, 0,1,0,0, 0,0,0,0}
    },
    // O
    {
        {0,1,1,0, 0,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,1,1,0, 0,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,1,1,0, 0,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,1,1,0, 0,1,1,0, 0,0,0,0, 0,0,0,0}
    },
    // S
    {
        {0,1,1,0, 1,1,0,0, 0,0,0,0, 0,0,0,0},
        {0,1,0,0, 0,1,1,0, 0,0,1,0, 0,0,0,0},
        {0,0,0,0, 0,1,1,0, 1,1,0,0, 0,0,0,0},
        {1,0,0,0, 1,1,0,0, 0,1,0,0, 0,0,0,0}
    },
    // T
    {
        {0,1,0,0, 1,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,1,0,0, 0,1,1,0, 0,1,0,0, 0,0,0,0},
        {0,0,0,0, 1,1,1,0, 0,1,0,0, 0,0,0,0},
        {0,1,0,0, 1,1,0,0, 0,1,0,0, 0,0,0,0}
    },
    // Z
    {
        {1,1,0,0, 0,1,1,0, 0,0,0,0, 0,0,0,0},
        {0,0,1,0, 0,1,1,0, 0,1,0,0, 0,0,0,0},
        {0,0,0,0, 1,1,0,0, 0,1,1,0, 0,0,0,0},
        {0,1,0,0, 1,1,0,0, 1,0,0,0, 0,0,0,0}
    }
};

int cx, cy;
int current_shape;
int current_rot;
int game_over = 0;
int score = 0;

unsigned int lcg_seed = 12345;
int rand_int(int max) {
    lcg_seed = (lcg_seed * 1103515245 + 12345) & 0x7FFFFFFF;
    return lcg_seed % max;
}

int check_collision(int shape, int rot, int px, int py) {
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (tetrominoes[shape][rot][y * 4 + x]) {
                int nx = px + x;
                int ny = py + y;
                if (nx < 0 || nx >= COLS || ny >= ROWS) return 1;
                if (ny >= 0 && board[ny][nx]) return 1;
            }
        }
    }
    return 0;
}

void spawn_piece() {
    current_shape = rand_int(7);
    current_rot = 0;
    cx = COLS / 2 - 2;
    cy = 0;
    if (check_collision(current_shape, current_rot, cx, cy)) {
        game_over = 1;
    }
}

void lock_piece() {
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (tetrominoes[current_shape][current_rot][y * 4 + x]) {
                int nx = cx + x;
                int ny = cy + y;
                if (ny >= 0 && ny < ROWS && nx >= 0 && nx < COLS) {
                    board[ny][nx] = current_shape + 1;
                }
            }
        }
    }
    
    int lines = 0;
    for (int y = ROWS - 1; y >= 0; y--) {
        int full = 1;
        for (int x = 0; x < COLS; x++) {
            if (!board[y][x]) { full = 0; break; }
        }
        if (full) {
            lines++;
            for (int yy = y; yy > 0; yy--) {
                for (int x = 0; x < COLS; x++) {
                    board[yy][x] = board[yy - 1][x];
                }
            }
            for (int x = 0; x < COLS; x++) board[0][x] = 0;
            y++; 
        }
    }
    
    if (lines == 1) score += 100;
    else if (lines == 2) score += 300;
    else if (lines == 3) score += 500;
    else if (lines == 4) score += 800;
    
    spawn_piece();
}

void draw_rect(wm_buf_t *buf, int x, int y, int w, int h, uint32_t color) {
    px_fill_rect(buf->pixels, buf->w, x, y, w, h, color);
}

void itoa(int val, char *str) {
    if (val == 0) {
        str[0] = '0';
        str[1] = '\0';
        return;
    }
    char temp[16];
    int i = 0;
    while (val > 0) {
        temp[i++] = '0' + (val % 10);
        val /= 10;
    }
    int j = 0;
    while (i > 0) {
        str[j++] = temp[--i];
    }
    str[j] = '\0';
}

static void render(wm_buf_t *buf) {
    /* Clear background (dark grey) */
    px_fill_rect(buf->pixels, buf->w, 0, 0, buf->w, buf->h, 0xFF1E1E2E);
    
    /* Draw board area background */
    px_fill_rect(buf->pixels, buf->w, MARGIN, MARGIN, COLS * CELL_SIZE, ROWS * CELL_SIZE, 0xFF11111B);
    
    /* Draw locked blocks */
    for (int y = 0; y < ROWS; y++) {
        for (int x = 0; x < COLS; x++) {
            if (board[y][x]) {
                uint32_t color = colors[board[y][x] - 1];
                if (game_over) color = 0xFF6C7086; // Grey out
                draw_rect(buf, MARGIN + x * CELL_SIZE + 1, MARGIN + y * CELL_SIZE + 1, CELL_SIZE - 2, CELL_SIZE - 2, color);
            }
        }
    }
    
    /* Draw current piece */
    if (!game_over) {
        for (int y = 0; y < 4; y++) {
            for (int x = 0; x < 4; x++) {
                if (tetrominoes[current_shape][current_rot][y * 4 + x]) {
                    int nx = cx + x;
                    int ny = cy + y;
                    if (ny >= 0 && nx >= 0) {
                        draw_rect(buf, MARGIN + nx * CELL_SIZE + 1, MARGIN + ny * CELL_SIZE + 1, CELL_SIZE - 2, CELL_SIZE - 2, colors[current_shape]);
                    }
                }
            }
        }
    }
    
    /* Draw score */
    int text_x = MARGIN * 2 + COLS * CELL_SIZE;
    px_str(buf->pixels, buf->w, buf->h, text_x, MARGIN, "SCORE", 2, 0xFFCDD6F4);
    
    char score_str[16];
    itoa(score, score_str);
    px_str(buf->pixels, buf->w, buf->h, text_x, MARGIN + 20, score_str, 2, 0xFFA6E3A1);
    
    if (game_over) {
        px_str(buf->pixels, buf->w, buf->h, text_x, MARGIN + 60, "GAME OVER", 2, 0xFFF38BA8);
        px_str(buf->pixels, buf->w, buf->h, text_x, MARGIN + 80, "Press SPACE", 1, 0xFFCDD6F4);
    }
}

int main(void) {
    long win = wm_create(100, 100, WIN_W, WIN_H, "Tetris");
    if (win < 0) exit(1);

    wm_buf_t buf;
    if (wm_get_buf(win, &buf) < 0) exit(1);

    lcg_seed = (unsigned int)get_ticks();
    
    for(int y=0; y<ROWS; y++)
        for(int x=0; x<COLS; x++)
            board[y][x] = 0;
            
    spawn_piece();

    long last_update = get_ticks();

    while (1) {
        wm_event_t ev;
        while (wm_poll(&ev)) {
            if (ev.type == WM_EVENT_KEY) {
                if (game_over) {
                    if (ev.key == '\n' || ev.key == ' ') {
                        game_over = 0;
                        score = 0;
                        for(int y=0; y<ROWS; y++)
                            for(int x=0; x<COLS; x++)
                                board[y][x] = 0;
                        spawn_piece();
                    }
                } else {
                    if (ev.key == 0x01 || ev.key == 'w' || ev.key == 'W') { // Up (Rotate)
                        int next_rot = (current_rot + 1) % 4;
                        if (!check_collision(current_shape, next_rot, cx, cy)) {
                            current_rot = next_rot;
                        }
                    }
                    if (ev.key == 0x02 || ev.key == 's' || ev.key == 'S') { // Down (Soft Drop)
                        if (!check_collision(current_shape, current_rot, cx, cy + 1)) {
                            cy++;
                            last_update = get_ticks(); // reset fall timer
                        } else {
                            lock_piece();
                        }
                    }
                    if (ev.key == 0x03 || ev.key == 'a' || ev.key == 'A') { // Left
                        if (!check_collision(current_shape, current_rot, cx - 1, cy)) cx--;
                    }
                    if (ev.key == 0x04 || ev.key == 'd' || ev.key == 'D') { // Right
                        if (!check_collision(current_shape, current_rot, cx + 1, cy)) cx++;
                    }
                    if (ev.key == ' ') { // Hard drop
                        while (!check_collision(current_shape, current_rot, cx, cy + 1)) {
                            cy++;
                        }
                        lock_piece();
                        last_update = get_ticks();
                    }
                }
            }
        }

        long now = get_ticks();
        if (!game_over && (now - last_update) >= 50) { /* 500ms per step */
            last_update = now;
            if (!check_collision(current_shape, current_rot, cx, cy + 1)) {
                cy++;
            } else {
                lock_piece();
            }
        }

        render(&buf);
        wm_present(win);
        
        /* Yield to prevent spinning at 100% CPU */
        sleep_ticks(1);
    }

    return 0;
}
