#include "kernel/gui.h"
#include "kernel/graphics.h"
#include "kernel/keyboard.h"
#include "kernel/kstring.h"
#include "kernel/kclock.h"
#include <stdint.h>
#include <stdbool.h>

#define GRID_SIZE 20
#define CELL_SIZE 17
#define BOARD_OFFSET_X 15
#define BOARD_OFFSET_Y 50
#define MAX_SNAKE_LEN (GRID_SIZE * GRID_SIZE)

typedef enum {
    DIR_UP,
    DIR_DOWN,
    DIR_LEFT,
    DIR_RIGHT
} direction_t;

typedef struct {
    int x;
    int y;
} point_t;

typedef struct {
    int win_id;
    bool active;
    bool paused;
    bool game_over;
    point_t snake[MAX_SNAKE_LEN];
    int length;
    direction_t dir;
    direction_t next_dir;
    
    point_t food;
    
    /* Bonus Yem Mekaniği */
    point_t bonus_food;
    bool bonus_active;
    uint32_t bonus_timer;

    int score;
    int high_score;
    
    uint32_t frame_count;
    uint32_t last_step_ms;
    uint32_t speed_ticks;
    uint32_t rng_seed;
} snake_game_t;

static snake_game_t g_snake;

/* Basit Rastgele Sayı Üreteci */
static uint32_t snake_rand(void) {
    g_snake.rng_seed = g_snake.rng_seed * 1103515245 + 12345;
    return (g_snake.rng_seed / 65536) % 32768;
}

/* Yiyecek Oluşturma */
static void spawn_food(point_t *out_pt) {
    bool valid = false;
    while (!valid) {
        out_pt->x = snake_rand() % GRID_SIZE;
        out_pt->y = snake_rand() % GRID_SIZE;
        valid = true;

        for (int i = 0; i < g_snake.length; i++) {
            if (g_snake.snake[i].x == out_pt->x && g_snake.snake[i].y == out_pt->y) {
                valid = false;
                break;
            }
        }
    }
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

/* Oyunu Sıfırla */
static void reset_game(void) {
    g_snake.length = 3;
    g_snake.snake[0] = (point_t){GRID_SIZE / 2, GRID_SIZE / 2};
    g_snake.snake[1] = (point_t){GRID_SIZE / 2 - 1, GRID_SIZE / 2};
    g_snake.snake[2] = (point_t){GRID_SIZE / 2 - 2, GRID_SIZE / 2};
    g_snake.dir = DIR_RIGHT;
    g_snake.next_dir = DIR_RIGHT;
    g_snake.score = 0;
    g_snake.game_over = false;
    g_snake.paused = false;
    g_snake.speed_ticks = 16;
    g_snake.bonus_active = false;
    g_snake.bonus_timer = 0;
    
    spawn_food(&g_snake.food);
}

/* Yılanı İlerletme Mantığı */
static void snake_update(void) {
    if (g_snake.game_over || g_snake.paused) return;

    g_snake.dir = g_snake.next_dir;
    point_t head = g_snake.snake[0];

    switch (g_snake.dir) {
        case DIR_UP:    head.y--; break;
        case DIR_DOWN:  head.y++; break;
        case DIR_LEFT:  head.x--; break;
        case DIR_RIGHT: head.x++; break;
    }

    /* Duvar Çarpışma Kontrolü */
    if (head.x < 0 || head.x >= GRID_SIZE || head.y < 0 || head.y >= GRID_SIZE) {
        g_snake.game_over = true;
        if (g_snake.score > g_snake.high_score) g_snake.high_score = g_snake.score;
        return;
    }

    /* Kendi Üstüne Basma Kontrolü */
    for (int i = 0; i < g_snake.length; i++) {
        if (g_snake.snake[i].x == head.x && g_snake.snake[i].y == head.y) {
            g_snake.game_over = true;
            if (g_snake.score > g_snake.high_score) g_snake.high_score = g_snake.score;
            return;
        }
    }

    /* Gövdeyi Kaydır */
    for (int i = g_snake.length - 1; i > 0; i--) {
        g_snake.snake[i] = g_snake.snake[i - 1];
    }
    g_snake.snake[0] = head;

    /* Normal Yiyecek Yeme Kontrolü */
    if (head.x == g_snake.food.x && head.y == g_snake.food.y) {
        if (g_snake.length < MAX_SNAKE_LEN) {
            g_snake.snake[g_snake.length] = g_snake.snake[g_snake.length - 1];
            g_snake.length++;
        }
        g_snake.score += 10;

        /* Her 40 puanda hızı biraz artır (Minimum 3 tick'e kadar) */
        if (g_snake.score % 40 == 0 && g_snake.speed_ticks > 3) {
            g_snake.speed_ticks--;
        }

        /* Şans Eseri Bonus Yem Çıkar (%25 ihtimal, aktif değilse) */
        if (!g_snake.bonus_active && (snake_rand() % 4 == 0)) {
            spawn_food(&g_snake.bonus_food);
            g_snake.bonus_active = true;
            g_snake.bonus_timer = 40; /* 40 adım geçerli */
        }

        spawn_food(&g_snake.food);
    }

    /* Bonus Yiyecek Kontrolü */
    if (g_snake.bonus_active) {
        if (head.x == g_snake.bonus_food.x && head.y == g_snake.bonus_food.y) {
            g_snake.score += 30;
            g_snake.bonus_active = false;
        } else {
            g_snake.bonus_timer--;
            if (g_snake.bonus_timer == 0) {
                g_snake.bonus_active = false;
            }
        }
    }
}

/* Klavye Girdileri */
static void snake_on_key(int win_id, char ch, uint8_t scancode) {
    (void)win_id;

    if (g_snake.game_over) {
        if (ch == 'r' || ch == 'R' || ch == ' ') {
            reset_game();
        }
        return;
    }

    if (ch == 'p' || ch == 'P') {
        g_snake.paused = !g_snake.paused;
        return;
    }

    /* Girdi Güvenliği: 'next_dir' üzerinden kontrol edilerek hızlı çift basış bug'ı önlenir */
    if ((ch == 'w' || ch == 'W' || scancode == 0x48) && g_snake.next_dir != DIR_DOWN) {
        g_snake.next_dir = DIR_UP;
    } else if ((ch == 's' || ch == 'S' || scancode == 0x50) && g_snake.next_dir != DIR_UP) {
        g_snake.next_dir = DIR_DOWN;
    } else if ((ch == 'a' || ch == 'A' || scancode == 0x4B) && g_snake.next_dir != DIR_RIGHT) {
        g_snake.next_dir = DIR_LEFT;
    } else if ((ch == 'd' || ch == 'D' || scancode == 0x4D) && g_snake.next_dir != DIR_LEFT) {
        g_snake.next_dir = DIR_RIGHT;
    }
}

/* Çizim Callback Fonksiyonu */
void snake_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win; (void)cw; (void)ch;

    /* Frame Güncelleme */
    g_snake.frame_count++;
    g_snake.rng_seed += g_snake.frame_count;
    {
        uint32_t now_ms = kclock_ms();
        if (now_ms - g_snake.last_step_ms >= g_snake.speed_ticks * 16u) {
            g_snake.last_step_ms = now_ms;
            snake_update();
        }
    }

    /* Catppuccin Renk Paleti */
    uint32_t bg_col       = graphics_rgb(24, 25, 38);     /* Derin Arka Plan */
    uint32_t board_bg1    = graphics_rgb(30, 32, 48);     /* Dama Koyu */
    uint32_t board_bg2    = graphics_rgb(36, 39, 58);     /* Dama Açık */
    uint32_t food_col     = graphics_rgb(243, 139, 168);   /* Pembe Yem */
    uint32_t bonus_col    = graphics_rgb(249, 226, 175);   /* Altın Bonus Yem */
    uint32_t text_col     = graphics_rgb(202, 211, 245);   /* Açık Metin */
    uint32_t warn_col     = graphics_rgb(250, 179, 135);   /* Şeftali Tonu */
    uint32_t eye_col      = graphics_rgb(17, 17, 27);      /* Göz Rengi */

    /* Arka Planı Temizle */
    graphics_fill_rect(cx, cy, cw, ch, bg_col);

    /* Başlık, Skor ve Rekor */
    char score_str[32] = "Skor: ";
    char num_buf[12];
    u32_to_str((uint32_t)g_snake.score, num_buf);
    k_strlcat(score_str, num_buf, sizeof(score_str));

    k_strlcat(score_str, " | Rekor: ", sizeof(score_str));
    u32_to_str((uint32_t)g_snake.high_score, num_buf);
    k_strlcat(score_str, num_buf, sizeof(score_str));

    ui_draw_text(score_str, cx + BOARD_OFFSET_X, cy + 15, text_col, bg_col, 13.0f);
    ui_draw_text("P: Duraklat", cx + 270, cy + 15, graphics_rgb(140, 143, 161), bg_col, 11.0f);

    /* Dama Tahtasını Çiz */
    int board_x = cx + BOARD_OFFSET_X;
    int board_y = cy + BOARD_OFFSET_Y;

    for (int y = 0; y < GRID_SIZE; y++) {
        for (int x = 0; x < GRID_SIZE; x++) {
            uint32_t cell_bg = ((x + y) % 2 == 0) ? board_bg1 : board_bg2;
            graphics_fill_rect(board_x + x * CELL_SIZE, board_y + y * CELL_SIZE, CELL_SIZE, CELL_SIZE, cell_bg);
        }
    }

    /* Normal Yemi Çiz */
    int fx = board_x + g_snake.food.x * CELL_SIZE + 2;
    int fy = board_y + g_snake.food.y * CELL_SIZE + 2;
    graphics_fill_rect(fx, fy, CELL_SIZE - 4, CELL_SIZE - 4, food_col);

    /* Bonus Yemi Çiz (Yanıp Sönme Efekti) */
    if (g_snake.bonus_active && ((kclock_ms() / 64) % 2 == 0)) {
        int bfx = board_x + g_snake.bonus_food.x * CELL_SIZE + 1;
        int bfy = board_y + g_snake.bonus_food.y * CELL_SIZE + 1;
        graphics_fill_rect(bfx, bfy, CELL_SIZE - 2, CELL_SIZE - 2, bonus_col);
    }

    /* Yılanı Çiz (Renk Geçişi / Gradient ile) */
    for (int i = 0; i < g_snake.length; i++) {
        int sx = board_x + g_snake.snake[i].x * CELL_SIZE + 1;
        int sy = board_y + g_snake.snake[i].y * CELL_SIZE + 1;

        uint32_t seg_color;
        if (i == 0) {
            seg_color = graphics_rgb(166, 227, 161); /* Yeşil Kafalık */
        } else {
            /* Kafadan kuyruğa doğru kademeli renk geçişi (Yeşil -> Turkuaz -> Mavi) */
            float factor = (float)i / (float)g_snake.length;
            uint8_t r = (uint8_t)(166 * (1.0f - factor) + 137 * factor);
            uint8_t g = (uint8_t)(227 * (1.0f - factor) + 180 * factor);
            uint8_t b = (uint8_t)(161 * (1.0f - factor) + 250 * factor);
            seg_color = graphics_rgb(r, g, b);
        }

        graphics_fill_rect(sx, sy, CELL_SIZE - 2, CELL_SIZE - 2, seg_color);

        /* Kafaya Göz Çizimi */
        if (i == 0) {
            int eye1_x = sx, eye1_y = sy;
            int eye2_x = sx, eye2_y = sy;

            switch (g_snake.dir) {
                case DIR_RIGHT:
                    eye1_x += 10; eye1_y += 3;
                    eye2_x += 10; eye2_y += 10;
                    break;
                case DIR_LEFT:
                    eye1_x += 3;  eye1_y += 3;
                    eye2_x += 3;  eye2_y += 10;
                    break;
                case DIR_UP:
                    eye1_x += 3;  eye1_y += 3;
                    eye2_x += 10; eye2_y += 3;
                    break;
                case DIR_DOWN:
                    eye1_x += 3;  eye1_y += 10;
                    eye2_x += 10; eye2_y += 10;
                    break;
            }
            graphics_fill_rect(eye1_x, eye1_y, 2, 2, eye_col);
            graphics_fill_rect(eye2_x, eye2_y, 2, 2, eye_col);
        }
    }

    /* Duraklatma Ekranı Overlay */
    if (g_snake.paused && !g_snake.game_over) {
        int board_dim = GRID_SIZE * CELL_SIZE;
        graphics_fill_rect(board_x + 60, board_y + 140, board_dim - 120, 50, graphics_rgb(17, 17, 27));
        ui_draw_text("DURAKLATILDI", board_x + 110, board_y + 158, text_col, graphics_rgb(17, 17, 27), 14.0f);
    }

    /* Game Over Ekranı Overlay */
    if (g_snake.game_over) {
        int board_dim = GRID_SIZE * CELL_SIZE;
        graphics_fill_rect(board_x + 30, board_y + 110, board_dim - 60, 90, graphics_rgb(17, 17, 27));
        ui_draw_text("GAME OVER!", board_x + 115, board_y + 130, graphics_rgb(243, 139, 168), graphics_rgb(17, 17, 27), 16.0f);
        ui_draw_text("Yeniden baslamak icin 'R' bas", board_x + 45, board_y + 165, warn_col, graphics_rgb(17, 17, 27), 12.0f);
    }
}

static void snake_on_close(int win_id) {
    (void)win_id;
    g_snake.active = false;
}

/* Oyunu Başlatan Ana Fonksiyon */
void snake_open(void) {
    if (g_snake.active) return;

    int win = opa_window_create("Yilan Oyunu", 370, 410, (void*)snake_draw_cb);
    if (win < 0) return;

    g_snake.win_id = win;
    g_snake.active = true;
    g_snake.rng_seed = 98765;
    g_snake.high_score = 0;
    reset_game();

    gui_set_key_callback(win, snake_on_key);
    gui_set_close_callback(win, snake_on_close);
}