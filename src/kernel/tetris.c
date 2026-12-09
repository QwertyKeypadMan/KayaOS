#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/keyboard.h"
#include "kernel/kstring.h"
#include <stdint.h>
#include <stdbool.h>

#define BOARD_WIDTH 10
#define BOARD_HEIGHT 20
#define CELL_SIZE 17
#define BOARD_OFFSET_X 15
#define BOARD_OFFSET_Y 40

/* 7 Klasik Tetramino Bloğu (4x4 Matris) */
static const uint8_t TETROMINOES[7][4][4] = {
    // 0: I (Açık Mavi)
    {{0,0,0,0}, {1,1,1,1}, {0,0,0,0}, {0,0,0,0}},
    // 1: J (Koyu Mavi)
    {{1,0,0,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0}},
    // 2: L (Turuncu)
    {{0,0,1,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0}},
    // 3: O (Sarı)
    {{0,1,1,0}, {0,1,1,0}, {0,0,0,0}, {0,0,0,0}},
    // 4: S (Yeşil)
    {{0,1,1,0}, {1,1,0,0}, {0,0,0,0}, {0,0,0,0}},
    // 5: T (Mor)
    {{0,1,0,0}, {1,1,1,0}, {0,0,0,0}, {0,0,0,0}},
    // 6: Z (Kırmızı)
    {{1,1,0,0}, {0,1,1,0}, {0,0,0,0}, {0,0,0,0}}
};

typedef struct {
    int win_id;
    bool active;
    bool paused;
    bool game_over;

    uint8_t board[BOARD_HEIGHT][BOARD_WIDTH]; /* 0: Boş, 1-7: Parça Renk Tipi */

    uint8_t cur_piece[4][4];
    int cur_type;
    int cur_x;
    int cur_y;

    int next_type;

    int score;
    int lines_cleared;
    int level;

    uint32_t frame_count;
    uint32_t last_step_ms;
    uint32_t drop_ticks;
    uint32_t rng_seed;
} tetris_game_t;

static tetris_game_t g_tetris;

/* Basit Rastgele Sayı Üreteci */
static uint32_t tetris_rand(void) {
    g_tetris.rng_seed = g_tetris.rng_seed * 1103515245 + 12345;
    return (g_tetris.rng_seed / 65536) % 32768;
}

/* Sayı Formatlama Yardımcısı */
static void u32_to_str(uint32_t val, char *buf) {
    if (val == 0) {
        buf[0] = '0';
        buf[1] = '\0';
        return;
    }
    char temp[12];
    int i = 0;
    while (val > 0) {
        temp[i++] = '0' + (val % 10);
        val /= 10;
    }
    int j = 0;
    while (i > 0) {
        buf[j++] = temp[--i];
    }
    buf[j] = '\0';
}

/* Çarpışma Kontrolü */
static bool check_collision(const uint8_t piece[4][4], int px, int py) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (piece[r][c] != 0) {
                int bx = px + c;
                int by = py + r;

                if (bx < 0 || bx >= BOARD_WIDTH || by >= BOARD_HEIGHT) {
                    return true;
                }
                if (by >= 0 && g_tetris.board[by][bx] != 0) {
                    return true;
                }
            }
        }
    }
    return false;
}

/* Yeni Parça Oluşturma */
static void spawn_piece(void) {
    g_tetris.cur_type = g_tetris.next_type;
    g_tetris.next_type = tetris_rand() % 7;

    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            g_tetris.cur_piece[r][c] = TETROMINOES[g_tetris.cur_type][r][c];
        }
    }

    g_tetris.cur_x = (BOARD_WIDTH / 2) - 2;
    g_tetris.cur_y = 0;

    if (check_collision(g_tetris.cur_piece, g_tetris.cur_x, g_tetris.cur_y)) {
        g_tetris.game_over = true;
    }
}

/* Parçayı Döndürme (Wall Kick İyileştirmeli) */
static void rotate_piece(void) {
    uint8_t temp[4][4];
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            temp[r][c] = g_tetris.cur_piece[3 - c][r];
        }
    }

    if (!check_collision(temp, g_tetris.cur_x, g_tetris.cur_y)) {
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                g_tetris.cur_piece[r][c] = temp[r][c];
    } else if (!check_collision(temp, g_tetris.cur_x - 1, g_tetris.cur_y)) { /* Sola kaydırıp dene */
        g_tetris.cur_x--;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                g_tetris.cur_piece[r][c] = temp[r][c];
    } else if (!check_collision(temp, g_tetris.cur_x + 1, g_tetris.cur_y)) { /* Sağa kaydırıp dene */
        g_tetris.cur_x++;
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++)
                g_tetris.cur_piece[r][c] = temp[r][c];
    }
}

/* Parçayı Tahtaya Sabitleme ve Satır Temizleme */
static void lock_piece(void) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (g_tetris.cur_piece[r][c] != 0) {
                int by = g_tetris.cur_y + r;
                int bx = g_tetris.cur_x + c;
                if (by >= 0 && by < BOARD_HEIGHT && bx >= 0 && bx < BOARD_WIDTH) {
                    g_tetris.board[by][bx] = g_tetris.cur_type + 1;
                }
            }
        }
    }

    /* Dolu Satırları Temizle */
    int lines_cleared_now = 0;
    for (int r = BOARD_HEIGHT - 1; r >= 0; r--) {
        bool full = true;
        for (int c = 0; c < BOARD_WIDTH; c++) {
            if (g_tetris.board[r][c] == 0) {
                full = false;
                break;
            }
        }
        if (full) {
            lines_cleared_now++;
            for (int y = r; y > 0; y--) {
                for (int x = 0; x < BOARD_WIDTH; x++) {
                    g_tetris.board[y][x] = g_tetris.board[y - 1][x];
                }
            }
            for (int x = 0; x < BOARD_WIDTH; x++) {
                g_tetris.board[0][x] = 0;
            }
            r++; /* Temizlenen satırın yerine yukarıdaki indiği için tekrar kontrol et */
        }
    }

    /* Puan ve Seviye Hesaplama */
    if (lines_cleared_now > 0) {
        static const int score_table[] = {0, 100, 300, 500, 800};
        g_tetris.score += score_table[lines_cleared_now] * g_tetris.level;
        g_tetris.lines_cleared += lines_cleared_now;

        g_tetris.level = 1 + (g_tetris.lines_cleared / 10);
        int new_drop_ticks = 16 - (g_tetris.level * 2);
        g_tetris.drop_ticks = (new_drop_ticks < 3) ? 3 : (uint32_t)new_drop_ticks;
    }

    spawn_piece();
}

/* Oyunu Sıfırla */
static void reset_game(void) {
    for (int r = 0; r < BOARD_HEIGHT; r++) {
        for (int c = 0; c < BOARD_WIDTH; c++) {
            g_tetris.board[r][c] = 0;
        }
    }

    g_tetris.score = 0;
    g_tetris.lines_cleared = 0;
    g_tetris.level = 1;
    g_tetris.drop_ticks = 14;
    g_tetris.game_over = false;
    g_tetris.paused = false;

    g_tetris.next_type = tetris_rand() % 7;
    spawn_piece();
}

/* Oyun Güncelleme Mantığı */
static void tetris_update(void) {
    if (g_tetris.game_over || g_tetris.paused) return;

    if (!check_collision(g_tetris.cur_piece, g_tetris.cur_x, g_tetris.cur_y + 1)) {
        g_tetris.cur_y++;
    } else {
        lock_piece();
    }
}

/* Klavye Kontrolleri */
static void tetris_on_key(int win_id, char ch, uint8_t scancode) {
    (void)win_id;

    if (g_tetris.game_over) {
        if (ch == 'r' || ch == 'R' || ch == ' ') {
            reset_game();
        }
        return;
    }

    if (ch == 'p' || ch == 'P') {
        g_tetris.paused = !g_tetris.paused;
        return;
    }

    if (g_tetris.paused) return;

    /* Sol - Sağ Hareket */
    if ((ch == 'a' || ch == 'A' || scancode == 0x4B)) {
        if (!check_collision(g_tetris.cur_piece, g_tetris.cur_x - 1, g_tetris.cur_y)) {
            g_tetris.cur_x--;
        }
    } else if ((ch == 'd' || ch == 'D' || scancode == 0x4D)) {
        if (!check_collision(g_tetris.cur_piece, g_tetris.cur_x + 1, g_tetris.cur_y)) {
            g_tetris.cur_x++;
        }
    }
    /* Hızlı Düşürme (Soft Drop) */
    else if ((ch == 's' || ch == 'S' || scancode == 0x50)) {
        if (!check_collision(g_tetris.cur_piece, g_tetris.cur_x, g_tetris.cur_y + 1)) {
            g_tetris.cur_y++;
            g_tetris.score += 1;
        }
    }
    /* Döndürme */
    else if ((ch == 'w' || ch == 'W' || scancode == 0x48 || ch == ' ')) {
        rotate_piece();
    }
}

/* Catppuccin Renk Paleti Alıcısı */
static uint32_t get_piece_color(int type) {
    switch (type) {
        case 1: return graphics_rgb(143, 219, 251); /* I: Açık Mavi */
        case 2: return graphics_rgb(137, 180, 250); /* J: Mavi */
        case 3: return graphics_rgb(250, 179, 135); /* L: Şeftali */
        case 4: return graphics_rgb(249, 226, 175); /* O: Sarı */
        case 5: return graphics_rgb(166, 227, 161); /* S: Yeşil */
        case 6: return graphics_rgb(203, 166, 247); /* T: Mor */
        case 7: return graphics_rgb(243, 139, 168); /* Z: Kırmızı */
        default: return graphics_rgb(30, 32, 48);
    }
}

/* Çizim Callback Fonksiyonu */
void tetris_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win; (void)cw; (void)ch;

    g_tetris.frame_count++;
    g_tetris.rng_seed += g_tetris.frame_count;
    {
        uint32_t now_ms = kclock_ms();
        if (now_ms - g_tetris.last_step_ms >= g_tetris.drop_ticks * 16u) {
            g_tetris.last_step_ms = now_ms;
            tetris_update();
        }
    }

    uint32_t bg_col      = graphics_rgb(24, 25, 38);   /* Arka Plan */
    uint32_t board_bg   = graphics_rgb(30, 32, 48);   /* Tahta Zemin */
    uint32_t grid_line  = graphics_rgb(45, 48, 71);   /* Izgara Çizgisi */
    uint32_t text_col   = graphics_rgb(202, 211, 245); /* Metin */
    uint32_t subtext    = graphics_rgb(140, 143, 161); /* Yan Metin */

    graphics_fill_rect(cx, cy, cw, ch, bg_col);

    int board_x = cx + BOARD_OFFSET_X;
    int board_y = cy + BOARD_OFFSET_Y;

    /* 1. Oyun Tahtasını ve Çerçevesini Çiz */
    graphics_fill_rect(board_x, board_y, BOARD_WIDTH * CELL_SIZE, BOARD_HEIGHT * CELL_SIZE, board_bg);

    for (int r = 0; r < BOARD_HEIGHT; r++) {
        for (int c = 0; c < BOARD_WIDTH; c++) {
            int cell_x = board_x + c * CELL_SIZE;
            int cell_y = board_y + r * CELL_SIZE;

            if (g_tetris.board[r][c] != 0) {
                graphics_fill_rect(cell_x + 1, cell_y + 1, CELL_SIZE - 2, CELL_SIZE - 2, get_piece_color(g_tetris.board[r][c]));
            } else {
                /* Hafif Izgara Çizgileri */
                graphics_fill_rect(cell_x, cell_y, CELL_SIZE, 1, grid_line);
                graphics_fill_rect(cell_x, cell_y, 1, CELL_SIZE, grid_line);
            }
        }
    }

    /* 2. Aktif Düşen Parçayı Çiz */
    if (!g_tetris.game_over) {
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                if (g_tetris.cur_piece[r][c] != 0) {
                    int bx = g_tetris.cur_x + c;
                    int by = g_tetris.cur_y + r;
                    if (by >= 0) {
                        int cell_x = board_x + bx * CELL_SIZE;
                        int cell_y = board_y + by * CELL_SIZE;
                        graphics_fill_rect(cell_x + 1, cell_y + 1, CELL_SIZE - 2, CELL_SIZE - 2, get_piece_color(g_tetris.cur_type + 1));
                    }
                }
            }
        }
    }

    /* 3. Sağ Panel (Skor, Seviye, Sonraki Parça) */
    int panel_x = board_x + (BOARD_WIDTH * CELL_SIZE) + 20;
    int panel_y = board_y;

    ui_draw_text("SONRAKI", panel_x, panel_y, text_col, bg_col, 12.0f);
    graphics_fill_rect(panel_x, panel_y + 18, 4 * CELL_SIZE, 4 * CELL_SIZE, board_bg);

    /* Sonraki Parça Önizleme */
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (TETROMINOES[g_tetris.next_type][r][c] != 0) {
                int px = panel_x + c * CELL_SIZE + 1;
                int py = panel_y + 18 + r * CELL_SIZE + 1;
                graphics_fill_rect(px, py, CELL_SIZE - 2, CELL_SIZE - 2, get_piece_color(g_tetris.next_type + 1));
            }
        }
    }

    /* Skor Bilgileri */
    char buf[16];
    
    ui_draw_text("SKOR", panel_x, panel_y + 100, subtext, bg_col, 11.0f);
    u32_to_str((uint32_t)g_tetris.score, buf);
    ui_draw_text(buf, panel_x, panel_y + 115, text_col, bg_col, 14.0f);

    ui_draw_text("SEVIYE", panel_x, panel_y + 145, subtext, bg_col, 11.0f);
    u32_to_str((uint32_t)g_tetris.level, buf);
    ui_draw_text(buf, panel_x, panel_y + 160, text_col, bg_col, 14.0f);

    ui_draw_text("SATIR", panel_x, panel_y + 190, subtext, bg_col, 11.0f);
    u32_to_str((uint32_t)g_tetris.lines_cleared, buf);
    ui_draw_text(buf, panel_x, panel_y + 205, text_col, bg_col, 14.0f);

    /* Kontrol Bilgilendirmesi */
    ui_draw_text("W/A/S/D: Yon", panel_x, panel_y + 260, subtext, bg_col, 10.0f);
    ui_draw_text("P: Duraklat", panel_x, panel_y + 275, subtext, bg_col, 10.0f);

    /* Duraklatma veya Game Over Mesajları */
    if (g_tetris.paused && !g_tetris.game_over) {
        graphics_fill_rect(board_x + 10, board_y + 140, 150, 40, graphics_rgb(17, 17, 27));
        ui_draw_text("DURAKLATILDI", board_x + 25, board_y + 152, text_col, graphics_rgb(17, 17, 27), 13.0f);
    }

    if (g_tetris.game_over) {
        graphics_fill_rect(board_x + 10, board_y + 130, 150, 60, graphics_rgb(17, 17, 27));
        ui_draw_text("GAME OVER!", board_x + 30, board_y + 142, graphics_rgb(243, 139, 168), graphics_rgb(17, 17, 27), 14.0f);
        ui_draw_text("'R' Yeniden", board_x + 35, board_y + 165, graphics_rgb(250, 179, 135), graphics_rgb(17, 17, 27), 11.0f);
    }
}

static void tetris_on_close(int win_id) {
    (void)win_id;
    g_tetris.active = false;
}

/* Başlatıcı Fonksiyon */
void tetris_open(void) {
    if (g_tetris.active) return;

    int win = opa_window_create("Tetris", 340, 400, (void*)tetris_draw_cb);
    if (win < 0) return;

    g_tetris.win_id = win;
    g_tetris.active = true;
    g_tetris.rng_seed = 54321;
    reset_game();

    gui_set_key_callback(win, tetris_on_key);
    gui_set_close_callback(win, tetris_on_close);
}