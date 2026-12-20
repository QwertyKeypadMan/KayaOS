#include "kernel/gui.h"
#include "kernel/kclock.h"
#include "kernel/graphics.h"
#include "kernel/ramfs.h"
#include "kernel/kstring.h"
#include "kernel/keyboard.h"
#include "kernel/kapp.h"
#include "kernel/version.h"
#include "kernel/apic.h"
#include "src/kernel/net/socket.h"
#include "kernel/io.h"
#include "kernel/driver/audio/ac97.h"
#include "kernel/audio/audio.h"
#include <stdint.h>
#include <stdbool.h>

#define TERM_COLS 50
#define INPUT_MAX 128
#define TERM_SCROLLBACK 256
#define TERM_CMD_HISTORY 32

/* Renkli Satır Yapısı */
typedef struct {
    char text[TERM_COLS];
    uint32_t color;
} kterm_line_t;

typedef struct {
    int win_id;
    kterm_line_t lines[TERM_SCROLLBACK];
    int line_count;          /* gecmis tamponundaki satir sayisi */
    int scroll_offset;       /* 0 = en yeni; >0 = yukari kaydirilmis */
    char input_buf[INPUT_MAX];
    int input_len;
    int current_dir_node;
    char cwd_path[128];
    uint32_t blink_timer; /* İmleç yanıp sönme zamanlayıcısı */
    /* Komut gecmisi (yukari/asagi ok tuslari) */
    char cmd_history[TERM_CMD_HISTORY][INPUT_MAX];
    int cmd_history_count;
    int cmd_history_pos;     /* count = yeni komut yaziliyor */
    char cmd_draft[INPUT_MAX];
} kterm_state_t;

static kterm_state_t g_term;
static bool g_term_active = false;
static int g_run_depth = 0; /* .op betik çalıştırma derinlik sınırı için */

/* Satır Ekleme (Renk Destekli, scrollback tamponlu) */
static void kterm_append_line(const char *text, uint32_t color) {
    if (text == NULL || text[0] == '\0') return;

    if (g_term.line_count >= TERM_SCROLLBACK) {
        for (int i = 0; i < TERM_SCROLLBACK - 1; i++) {
            g_term.lines[i] = g_term.lines[i + 1];
        }
        g_term.line_count = TERM_SCROLLBACK - 1;
    }
    kterm_line_t *dst = &g_term.lines[g_term.line_count++];
    k_strlcpy(dst->text, text, TERM_COLS);
    dst->color = color;

    /* Kullanici yukari kaydirmissa ayni bolgeyi koru. */
    if (g_term.scroll_offset > 0) g_term.scroll_offset++;
}

/* Pencere yuksekligine gore gorunur gecmis satiri sayisi (prompt haric). */
static int kterm_visible_rows(int content_h) {
    int margin_y = 10;
    int line_height = 14;
    int available = content_h - margin_y * 2 - line_height;
    int rows = available / line_height;
    if (rows < 1) rows = 1;
    return rows;
}

static void kterm_set_scroll(int win_id, int delta) {
    int cw = 0, ch = 250;
    gui_window_content_size(win_id, &cw, &ch);
    int rows = kterm_visible_rows(ch);
    int max_scroll = g_term.line_count - rows;
    if (max_scroll < 0) max_scroll = 0;
    g_term.scroll_offset += delta;
    if (g_term.scroll_offset > max_scroll) g_term.scroll_offset = max_scroll;
    if (g_term.scroll_offset < 0) g_term.scroll_offset = 0;
}

static void kterm_history_add(const char *cmd) {
    if (cmd == NULL || cmd[0] == '\0') return;
    if (g_term.cmd_history_count > 0 &&
        k_streq(g_term.cmd_history[g_term.cmd_history_count - 1], cmd)) {
        g_term.cmd_history_pos = g_term.cmd_history_count;
        return;
    }
    if (g_term.cmd_history_count >= TERM_CMD_HISTORY) {
        for (int i = 0; i < TERM_CMD_HISTORY - 1; i++) {
            k_strlcpy(g_term.cmd_history[i], g_term.cmd_history[i + 1], INPUT_MAX);
        }
        g_term.cmd_history_count = TERM_CMD_HISTORY - 1;
    }
    k_strlcpy(g_term.cmd_history[g_term.cmd_history_count++], cmd, INPUT_MAX);
    g_term.cmd_history_pos = g_term.cmd_history_count;
}

/* Ring3 uygulamalarinin (CON_ACT_PRINT_LINE) terminale satir eklemesi icin
 * disa acilan sarmalayici. Boylece uygulama ciktisi sabit ekran koordinatlarina
 * cizilmek yerine terminal gecmisinde kalici olur. */
void kterm_print_line(const char *text) {
    if (text == NULL) return;
    kterm_append_line(text, graphics_rgb(202, 211, 245));
}

/* "a.b.c.d" bicimindeki IP adresini 4 baytlik diziye cevirir */
static bool parse_ipv4(const char *s, uint8_t out[4]) {
    int part = 0, val = 0, digits = 0;
    for (int i = 0; ; i++) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            digits++;
            if (val > 255) return false;
        } else if (c == '.' || c == '\0') {
            if (digits == 0 || part >= 4) return false;
            out[part++] = (uint8_t)val;
            val = 0;
            digits = 0;
            if (c == '\0') break;
        } else {
            return false;
        }
    }
    return part == 4;
}

/* Basit ondalik sayi ayristirici, hata durumunda -1 doner */
static int parse_uint_simple(const char *s) {
    if (s[0] == '\0') return -1;
    int val = 0;
    for (int i = 0; s[i] != '\0'; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        val = val * 10 + (s[i] - '0');
    }
    return val;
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

/* Uzantı Kontrolü (.op kontrolü için) */
static bool has_op_extension(const char *path) {
    size_t length = k_strlen(path);
    return length >= 3 && k_streq(path + length - 3, ".op");
}

/* Özyinelemeli Ağaç Yapısı Yazdırma (tree komutu için) */
static void kterm_tree_recursive(int node_id, int depth) {
    const ramfs_node_t *node = ramfs_get(node_id);
    if (!node) return;

    char line[TERM_COLS];
    int indent = depth * 2;
    if (indent >= TERM_COLS - 4) indent = TERM_COLS - 4;

    for (int i = 0; i < indent; i++) {
        line[i] = ' ';
    }
    line[indent] = '\0';

    if (node_id == ramfs_root()) {
        k_strlcat(line, "/", sizeof(line));
        kterm_append_line(line, graphics_rgb(137, 220, 235));
    } else {
        k_strlcat(line, node->name, sizeof(line));
        if (node->type == RAMFS_NODE_DIR) {
            k_strlcat(line, "/", sizeof(line));
            kterm_append_line(line, graphics_rgb(137, 220, 235));
        } else {
            kterm_append_line(line, graphics_rgb(202, 211, 245));
        }
    }

    if (node->type != RAMFS_NODE_DIR) return;

    int child = node->first_child;
    while (child >= 0) {
        kterm_tree_recursive(child, depth + 1);
        const ramfs_node_t *child_node = ramfs_get(child);
        child = child_node ? child_node->next_sibling : -1;
    }
}

/* Komut Ayrıştırıcı ve Yürütücü */
static void kterm_dispatch_cmd(const char *input_str) {
    /* Yenilenmiş Renk Tanımları */
    uint32_t col_text   = graphics_rgb(202, 211, 245);  /* Genel Metin */
    uint32_t col_info   = graphics_rgb(137, 220, 235);  /* Cyan Bilgi */
    uint32_t col_warn   = graphics_rgb(250, 179, 135);  /* Şeftali/Turuncu Uyarı */
    uint32_t col_error  = graphics_rgb(243, 139, 168);  /* Pembe/Kırmızı Hata */

    char cmd[32];
    char arg[96];
    cmd[0] = '\0';
    arg[0] = '\0';

    int i = 0;
    while (input_str[i] == ' ') i++;
    int c = 0;
    while (input_str[i] != '\0' && input_str[i] != ' ' && c < 31) {
        cmd[c++] = input_str[i++];
    }
    cmd[c] = '\0';

    while (input_str[i] == ' ') i++;
    int a = 0;
    while (input_str[i] != '\0' && a < 95) {
        arg[a++] = input_str[i++];
    }
    arg[a] = '\0';

    if (cmd[0] == '\0') return;

    /* KOMUT MANTIĞI */
    if (k_streq(cmd, "help")) {
        kterm_append_line("Komutlar:", col_info);
        kterm_append_line("help, clear, version, pwd, cd, ls, cat, run", col_info);
        kterm_append_line("runelf <elf>, runapp <kapp>, touch, mkdir, write, append", col_info);
        kterm_append_line("echo, rm, tree, mem, beep [f] [ms], play <dosya.wav>", graphics_rgb(166, 227, 161));
        kterm_append_line("volume <0-100>, sndstat, stop, nettest <ip> <p>, reboot, halt, exit", col_info);
    } else if (k_streq(cmd, "clear")) {
        g_term.line_count = 0;
        g_term.scroll_offset = 0;
    } else if (k_streq(cmd, "version")) {
        kterm_append_line(KAYAOS_NAME " " KAYAOS_VERSION " (" KAYAOS_ARCH ")", col_info);
    } else if (k_streq(cmd, "pwd")) {
        kterm_append_line(g_term.cwd_path, col_info);
    } else if (k_streq(cmd, "cd")) {
        if (arg[0] == '\0' || k_streq(arg, "/") || k_streq(arg, "~")) {
            g_term.current_dir_node = ramfs_root();
            k_strlcpy(g_term.cwd_path, "/", sizeof(g_term.cwd_path));
        } else if (k_streq(arg, "..")) {
            if (!k_streq(g_term.cwd_path, "/")) {
                int len = (int)k_strlen(g_term.cwd_path);
                int last_slash = -1;
                for (int s = len - 1; s >= 0; s--) {
                    if (g_term.cwd_path[s] == '/') {
                        last_slash = s;
                        break;
                    }
                }
                if (last_slash > 0) {
                    g_term.cwd_path[last_slash] = '\0';
                } else {
                    k_strlcpy(g_term.cwd_path, "/", sizeof(g_term.cwd_path));
                }

                int parent_node = ramfs_resolve(ramfs_root(), g_term.cwd_path);
                g_term.current_dir_node = (parent_node >= 0) ? parent_node : ramfs_root();
            }
        } else {
            int target_node = (arg[0] == '/') 
                ? ramfs_resolve(ramfs_root(), arg) 
                : ramfs_resolve(g_term.current_dir_node, arg);

            if (target_node >= 0) {
                const ramfs_node_t *tnode = ramfs_get(target_node);
                if (tnode && tnode->type == RAMFS_NODE_DIR) {
                    g_term.current_dir_node = target_node;
                    if (arg[0] == '/') {
                        k_strlcpy(g_term.cwd_path, arg, sizeof(g_term.cwd_path));
                    } else {
                        if (!k_streq(g_term.cwd_path, "/")) {
                            k_strlcat(g_term.cwd_path, "/", sizeof(g_term.cwd_path));
                        }
                        k_strlcat(g_term.cwd_path, arg, sizeof(g_term.cwd_path));
                    }
                } else {
                    kterm_append_line("Hata: Hedef bir dizin değil.", col_error);
                }
            } else {
                kterm_append_line("Dizin bulunamadı.", col_error);
            }
        }
    } else if (k_streq(cmd, "ls")) {
        int dir = (arg[0] != '\0') ? ramfs_resolve(g_term.current_dir_node, arg) : g_term.current_dir_node;
        if (dir < 0) {
            kterm_append_line("Dizin bulunamadı.", col_error);
        } else {
            const ramfs_node_t *node = ramfs_get(dir);
            if (node && node->type == RAMFS_NODE_DIR) {
                int child = node->first_child;
                if (child < 0) {
                    kterm_append_line("(Dizin boş)", graphics_rgb(140, 143, 161));
                }
                while (child >= 0) {
                    const ramfs_node_t *cnode = ramfs_get(child);
                    if (cnode) {
                        uint32_t item_color = (cnode->type == RAMFS_NODE_DIR) 
                                               ? graphics_rgb(137, 220, 235)  
                                               : graphics_rgb(202, 211, 245); 
                        kterm_append_line(cnode->name, item_color);
                    }
                    child = cnode->next_sibling;
                }
            }
        }
    } else if (k_streq(cmd, "cat")) {
        if (arg[0] == '\0') {
            kterm_append_line("Kullanım: cat <dosya>", col_warn);
        } else {
            int target = ramfs_resolve(g_term.current_dir_node, arg);
            if (target < 0) {
                kterm_append_line("Dosya bulunamadı.", col_error);
            } else {
                const ramfs_node_t *node = ramfs_get(target);
                if (!node || node->type != RAMFS_NODE_FILE) {
                    kterm_append_line("Hata: Geçerli bir dosya değil.", col_error);
                } else if (node->size == 0) {
                    kterm_append_line("(Dosya bos)", graphics_rgb(140, 143, 161));
                } else {
                    size_t offset = 0;
                    while (offset < node->size) {
                        char line_buf[TERM_COLS];
                        size_t l_idx = 0;
                        while (offset < node->size && node->data[offset] != '\n' && l_idx < TERM_COLS - 1) {
                            line_buf[l_idx++] = node->data[offset++];
                        }
                        while (offset < node->size && node->data[offset] != '\n') {
                            offset++;
                        }
                        if (offset < node->size && node->data[offset] == '\n') {
                            offset++;
                        }
                        line_buf[l_idx] = '\0';
                        kterm_append_line(line_buf, col_text);
                    }
                }
            }
        }
    } else if (k_streq(cmd, "run")) {
        if (arg[0] == '\0') {
            kterm_append_line("Kullanım: run <program.op>", col_warn);
        } else if (!has_op_extension(arg)) {
            kterm_append_line("Hata: Program .op uzantılı olmalıdır.", col_error);
        } else if (g_run_depth >= 4) {
            kterm_append_line("Hata: Iç içe program sınırı aşıldı.", col_error);
        } else {
            int target = ramfs_resolve(g_term.current_dir_node, arg);
            if (target < 0) {
                kterm_append_line("Program bulunamadi.", col_error);
            } else {
                const ramfs_node_t *node = ramfs_get(target);
                if (!node || node->type != RAMFS_NODE_FILE) {
                    kterm_append_line("Hata: Geçerli bir dosya değil.", col_error);
                } else {
                    char run_msg[TERM_COLS];
                    k_strlcpy(run_msg, "[run] ", sizeof(run_msg));
                    k_strlcat(run_msg, arg, sizeof(run_msg));
                    kterm_append_line(run_msg, col_warn);

                    g_run_depth++;
                    size_t offset = 0;
                    while (offset < node->size) {
                        char line[128];
                        size_t length = 0;

                        while (offset < node->size && node->data[offset] != '\n' && length + 1 < sizeof(line)) {
                            line[length++] = node->data[offset++];
                        }
                        while (offset < node->size && node->data[offset] != '\n') {
                            offset++;
                        }
                        if (offset < node->size && node->data[offset] == '\n') {
                            offset++;
                        }
                        line[length] = '\0';

                        /* Başındaki boşlukları geç */
                        char *cursor = line;
                        while (*cursor != '\0' && k_isspace(*cursor)) {
                            cursor++;
                        }

                        /* Boş satır veya yorum satırını atla */
                        if (*cursor == '\0' || *cursor == '#') {
                            continue;
                        }

                        /* Ekrana 'op> komut' yazısını ekle */
                        char op_line[TERM_COLS];
                        k_strlcpy(op_line, "op> ", sizeof(op_line));
                        k_strlcat(op_line, cursor, sizeof(op_line));
                        kterm_append_line(op_line, graphics_rgb(140, 143, 161));

                        /* Komutu çalıştır */
                        kterm_dispatch_cmd(cursor);
                    }
                    g_run_depth--;
                }
            }
        }
    } else if (k_streq(cmd, "mkdir")) {
        if (arg[0] != '\0') {
            ramfs_mkdir(g_term.current_dir_node, arg);
            kterm_append_line("Dizin oluşturuldu.", col_info);
        } else {
            kterm_append_line("Kullanım: mkdir <dizin_adı>", col_warn);
        }
    } else if (k_streq(cmd, "touch")) {
        if (arg[0] != '\0') {
            ramfs_touch(g_term.current_dir_node, arg);
            kterm_append_line("Dosya oluşturuldu.", col_info);
        } else {
            kterm_append_line("Kullanım: touch <dosya_adı>", col_warn);
        }
    } else if (k_streq(cmd, "write") || k_streq(cmd, "append")) {
        bool is_append = k_streq(cmd, "append");
        char file_name[32];
        char write_text[96];
        file_name[0] = '\0';
        write_text[0] = '\0';

        int idx = 0;
        while (arg[idx] == ' ') idx++;
        int f_idx = 0;
        while (arg[idx] != '\0' && arg[idx] != ' ' && f_idx < 31) {
            file_name[f_idx++] = arg[idx++];
        }
        file_name[f_idx] = '\0';

        while (arg[idx] == ' ') idx++;
        int t_idx = 0;
        while (arg[idx] != '\0' && t_idx < 95) {
            write_text[t_idx++] = arg[idx++];
        }
        write_text[t_idx] = '\0';

        if (file_name[0] == '\0') {
            kterm_append_line(is_append ? "Kullanım: append <dosya> <metin>" : "Kullanım: write <dosya> <metin>", col_warn);
        } else {
            int res = ramfs_write_file(g_term.current_dir_node, file_name, write_text, is_append);
            if (res < 0) {
                kterm_append_line("Yazma hatası.", col_error);
            } else {
                kterm_append_line("Dosyaya yazıldı.", col_info);
            }
        }
    } else if (k_streq(cmd, "echo")) {
        kterm_append_line(arg, col_text);
    } else if (k_streq(cmd, "rm")) {
        if (arg[0] == '\0') {
            kterm_append_line("Kullanım: rm <dosya_veya_dizin>", col_warn);
        } else {
            int res = ramfs_remove(g_term.current_dir_node, arg);
            if (res < 0) {
                kterm_append_line("Silme hatası.", col_error);
            } else {
                kterm_append_line("Silindi.", col_info);
            }
        }
    } else if (k_streq(cmd, "tree")) {
        int target = (arg[0] != '\0') ? ramfs_resolve(g_term.current_dir_node, arg) : g_term.current_dir_node;
        if (target < 0) {
            kterm_append_line("Dizin bulunamadı.", col_error);
        } else {
            kterm_tree_recursive(target, 0);
        }
    } else if (k_streq(cmd, "mem")) {
        char buf[TERM_COLS];
        char num[16];

        k_strlcpy(buf, "Nodes: ", sizeof(buf));
        u32_to_str((uint32_t)ramfs_used_nodes(), num);
        k_strlcat(buf, num, sizeof(buf));
        k_strlcat(buf, "/", sizeof(buf));
        u32_to_str((uint32_t)ramfs_total_nodes(), num);
        k_strlcat(buf, num, sizeof(buf));
        kterm_append_line(buf, col_info);

        k_strlcpy(buf, "Bytes: ", sizeof(buf));
        u32_to_str((uint32_t)ramfs_used_bytes(), num);
        k_strlcat(buf, num, sizeof(buf));
        k_strlcat(buf, "/", sizeof(buf));
        u32_to_str((uint32_t)ramfs_total_bytes(), num);
        k_strlcat(buf, num, sizeof(buf));
        kterm_append_line(buf, col_info);
    } else if (k_streq(cmd, "reboot")) {
        kterm_append_line("Yeniden başlatılıyor...", col_warn);
        outb(0x64, 0xFE);
        for (;;) { __asm__ __volatile__("hlt"); }
    } else if (k_streq(cmd, "halt")) {
        kernel_panic("Kullanıcı isteği ile sistem durduruldu.");
        for (;;) { __asm__ __volatile__("cli; hlt"); }
    } else if (k_streq(cmd, "nettest")) {
        char ip_str[32];
        char port_str[16];
        int ai = 0, pi = 0, i = 0;

        while (arg[i] == ' ') i++;
        while (arg[i] != '\0' && arg[i] != ' ' && ai < 31) ip_str[ai++] = arg[i++];
        ip_str[ai] = '\0';

        while (arg[i] == ' ') i++;
        while (arg[i] != '\0' && pi < 15) port_str[pi++] = arg[i++];
        port_str[pi] = '\0';

        uint8_t ip_bytes[4];
        int port = parse_uint_simple(port_str);

        if (ip_str[0] == '\0' || port <= 0 || port > 65535 || !parse_ipv4(ip_str, ip_bytes)) {
            kterm_append_line("Kullanım: nettest <ip> <port>  (örn: nettest 10.0.2.2 8080)", col_warn);
        } else {
            kterm_append_line("Bağlanılıyor...", col_info);

            int sock = k_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (sock < 0) {
                kterm_append_line("Soket olşsturulamadı.", col_error);
            } else {
                struct sockaddr_in dest_addr;
                dest_addr.sin_family = AF_INET;
                dest_addr.sin_port = (uint16_t)(((port & 0xFF) << 8) | ((port >> 8) & 0xFF));
                dest_addr.sin_addr.s_addr = ((uint32_t)ip_bytes[0]) |
                                             ((uint32_t)ip_bytes[1] << 8) |
                                             ((uint32_t)ip_bytes[2] << 16) |
                                             ((uint32_t)ip_bytes[3] << 24);

                if (k_connect(sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr)) == 0) {
                    kterm_append_line("TCP el sikisma BASARILI!", graphics_rgb(166, 227, 161));

                    const char *req = "GET / HTTP/1.0\r\nHost: kayaos-test\r\n\r\n";
                    int sent = k_send(sock, req, k_strlen(req), 0);

                    char numbuf[12];
                    char line[TERM_COLS];
                    u32_to_str((uint32_t)(sent > 0 ? sent : 0), numbuf);
                    k_strlcpy(line, "Gönderilen bayt: ", sizeof(line));
                    k_strlcat(line, numbuf, sizeof(line));
                    kterm_append_line(line, col_info);

                    char rx[513];
                    int total = 0;
                    for (int tries = 0; tries < 200; tries++) {
                        int n = k_recv(sock, rx + total, sizeof(rx) - 1 - (size_t)total, 0);
                        if (n > 0) {
                            total += n;
                            if ((size_t)total >= sizeof(rx) - 1) break;
                        }
                        apic_delay_ms(10);
                    }
                    rx[total] = '\0';

                    u32_to_str((uint32_t)total, numbuf);
                    k_strlcpy(line, "Alınan bayt: ", sizeof(line));
                    k_strlcat(line, numbuf, sizeof(line));
                    kterm_append_line(line, col_info);

                    if (total > 0) {
                        char first_line[TERM_COLS];
                        int fi = 0;
                        for (int ci = 0; ci < total && rx[ci] != '\r' && rx[ci] != '\n' && fi < TERM_COLS - 1; ci++) {
                            first_line[fi++] = rx[ci];
                        }
                        first_line[fi] = '\0';
                        kterm_append_line(first_line, graphics_rgb(166, 227, 161));
                    }

                    k_close_socket(sock);
                } else {
                    kterm_append_line("TCP el şıkışma BASARISIZ sonuçlandı (zaman aşımı).", col_error);
                    k_close_socket(sock);
                }
            }
        }
    } else if (k_streq(cmd, "beep")) {
        char f_str[16] = {0}, d_str[16] = {0}, v_str[16] = {0};
        int ai = 0, di = 0, vi = 0, idx = 0;
        while (arg[idx] == ' ') idx++;
        while (arg[idx] != '\0' && arg[idx] != ' ' && ai < 15) f_str[ai++] = arg[idx++];
        while (arg[idx] == ' ') idx++;
        while (arg[idx] != '\0' && arg[idx] != ' ' && di < 15) d_str[di++] = arg[idx++];
        while (arg[idx] == ' ') idx++;
        while (arg[idx] != '\0' && arg[idx] != ' ' && vi < 15) v_str[vi++] = arg[idx++];

        int freq = (f_str[0] != '\0') ? parse_uint_simple(f_str) : 440;
        int dur  = (d_str[0] != '\0') ? parse_uint_simple(d_str) : 300;
        int vol  = (v_str[0] != '\0') ? parse_uint_simple(v_str) : 80;

        if (freq <= 0 || freq > 20000) freq = 440;
        if (dur <= 0 || dur > 10000) dur = 300;
        if (vol <= 0 || vol > 100) vol = 80;

        if (!ac97_is_present()) {
            kterm_append_line("AC97 ses kartı tespit edilemedi.", col_error);
        } else {
            char msg[TERM_COLS];
            char num1[12], num2[12];
            u32_to_str((uint32_t)freq, num1);
            u32_to_str((uint32_t)dur, num2);
            k_strlcpy(msg, "Bip: ", sizeof(msg));
            k_strlcat(msg, num1, sizeof(msg));
            k_strlcat(msg, "Hz (", sizeof(msg));
            k_strlcat(msg, num2, sizeof(msg));
            k_strlcat(msg, "ms)", sizeof(msg));
            kterm_append_line(msg, graphics_rgb(166, 227, 161));

            audio_beep((uint32_t)freq, (uint32_t)dur, (uint8_t)vol);
        }
    } else if (k_streq(cmd, "play")) {
        if (arg[0] == '\0') {
            kterm_append_line("Kullanım: play <dosya.wav>", col_warn);
        } else if (!ac97_is_present()) {
            kterm_append_line("AC97 ses kartı tespit edilemedi.", col_error);
        } else {
            char msg[TERM_COLS];
            k_strlcpy(msg, "Caliniyor: ", sizeof(msg));
            k_strlcat(msg, arg, sizeof(msg));
            kterm_append_line(msg, graphics_rgb(166, 227, 161));

            if (!audio_play_wav_file(arg)) {
                kterm_append_line("Hata: WAV dosyası oynatılamadı.", col_error);
            }
        }
    } else if (k_streq(cmd, "volume")) {
        if (arg[0] == '\0') {
            ac97_info_t info;
            ac97_get_info(&info);
            if (info.present) {
                char msg[TERM_COLS], num[12];
                u32_to_str((uint32_t)info.master_volume, num);
                k_strlcpy(msg, "Ses Seviyesi: %", sizeof(msg));
                k_strlcat(msg, num, sizeof(msg));
                kterm_append_line(msg, col_info);
            } else {
                kterm_append_line("AC97 ses kartı tespit edilemedi.", col_error);
            }
        } else {
            int vol = parse_uint_simple(arg);
            if (vol < 0 || vol > 100) {
                kterm_append_line("Kullanım: volume <0-100>", col_warn);
            } else {
                audio_set_volume((uint8_t)vol, (uint8_t)vol);
                char msg[TERM_COLS], num[12];
                u32_to_str((uint32_t)vol, num);
                k_strlcpy(msg, "Ses ayarlandı: %", sizeof(msg));
                k_strlcat(msg, num, sizeof(msg));
                kterm_append_line(msg, graphics_rgb(166, 227, 161));
            }
        }
    } else if (k_streq(cmd, "sndstat")) {
        ac97_info_t info;
        ac97_get_info(&info);
        if (!info.present) {
            kterm_append_line("AC97: Donanım tespit edilemedi.", col_error);
        } else {
            kterm_append_line("=== AC97 Audio Status ===", graphics_rgb(166, 227, 161));

            char line[TERM_COLS], num[16];
            k_strlcpy(line, "Mixer: 0x", sizeof(line));
            u32_to_str((uint32_t)info.nambar, num);
            k_strlcat(line, num, sizeof(line));
            k_strlcat(line, " | BusMaster: 0x", sizeof(line));
            u32_to_str((uint32_t)info.nabmbar, num);
            k_strlcat(line, num, sizeof(line));
            kterm_append_line(line, col_info);

            k_strlcpy(line, "Sample Rate: ", sizeof(line));
            u32_to_str(info.sample_rate, num);
            k_strlcat(line, num, sizeof(line));
            k_strlcat(line, " Hz", sizeof(line));
            if (info.vra_supported) k_strlcat(line, " (VRA)", sizeof(line));
            kterm_append_line(line, col_info);

            k_strlcpy(line, "Master: %", sizeof(line));
            u32_to_str((uint32_t)info.master_volume, num);
            k_strlcat(line, num, sizeof(line));
            k_strlcat(line, " | PCM: %", sizeof(line));
            u32_to_str((uint32_t)info.pcm_volume, num);
            k_strlcat(line, num, sizeof(line));
            kterm_append_line(line, col_info);

            k_strlcpy(line, "Durum: ", sizeof(line));
            k_strlcat(line, info.playing ? "CALIYOR (DMA Aktif)" : "BOSTA", sizeof(line));
            kterm_append_line(line, info.playing ? graphics_rgb(166, 227, 161) : col_text);
        }
    } else if (k_streq(cmd, "stop")) {
        audio_stop();
        kterm_append_line("Ses durduruldu.", col_info);
    } else if (k_streq(cmd, "runelf")) {
        if (arg[0] == '\0') {
            kterm_append_line("Kullanım: runelf <dosya>  (örn: runelf /hello.elf)", col_warn);
        } else {
            kterm_append_line("ELF yukleniyor, yeni Ring3 sureci kuyruga aliniyor...", col_info);
            extern int run_elf_from_ramfs(const char *filename);
            int rc = run_elf_from_ramfs(arg);
            if (rc < 0) {
                kterm_append_line("ELF yüklenemedi (serial log'a bak).", col_error);
            } else {
                kterm_append_line("Surec olusturuldu; pencere/terminal arkada calisiyor.", col_info);
            }
        }
    } else if (k_streq(cmd, "runapp")) {
        if (arg[0] == '\0') {
            kterm_append_line("Kullanım: runapp <dosya.kapp> [arg...]", col_warn);
        } else {
            /* M5: ilk bosluga kadar yol, geri kalani uygulama argumani. */
            char path[128];
            int pi = 0;
            const char *p = arg;
            while (*p != '\0' && *p != ' ' && pi < (int)sizeof(path) - 1) {
                path[pi++] = *p++;
            }
            path[pi] = '\0';
            while (*p == ' ') p++;

            kterm_append_line("KAPP yukleniyor, yeni Ring3 sureci kuyruga aliniyor...", col_info);
            int rc = run_kapp_from_ramfs_args(path, (*p != '\0') ? p : NULL);
            if (rc < 0) {
                kterm_append_line("KAPP yüklenemedi (serial log'a bak).", col_error);
            } else {
                kterm_append_line("Surec olusturuldu; pencere/terminal arkada calisiyor.", col_info);
            }
        }
    } else if (k_streq(cmd, "exit")) {
        close_window(g_term.win_id);
    } else {
        kterm_append_line("Bilinmeyen komut.", col_error);
    }
}

static void kterm_execute_command(void) {
    if (g_term.input_len == 0) return;

    g_term.scroll_offset = 0;

    /* Ekrana geçmiş satır olarak kullanıcı girdisini ekle ([dizin] > komut) */
    char prompt_line[TERM_COLS];
    k_strlcpy(prompt_line, "[", sizeof(prompt_line));
    k_strlcat(prompt_line, g_term.cwd_path, sizeof(prompt_line));
    k_strlcat(prompt_line, "] > ", sizeof(prompt_line));
    k_strlcat(prompt_line, g_term.input_buf, sizeof(prompt_line));

    kterm_append_line(prompt_line, graphics_rgb(202, 211, 245));
    kterm_history_add(g_term.input_buf);

    /* Komut İşleme */
    kterm_dispatch_cmd(g_term.input_buf);

    g_term.input_len = 0;
    g_term.input_buf[0] = '\0';
    g_term.cmd_history_pos = g_term.cmd_history_count;
    g_term.cmd_draft[0] = '\0';
}

static void kterm_on_wheel(int win_id, int x, int y, int delta) {
    (void)x; (void)y;
    if (!g_term_active || win_id != g_term.win_id || delta == 0) return;
    kterm_set_scroll(win_id, delta * 3);
}

static void kterm_on_mouse(int win_id, int x, int y, uint8_t buttons) {
    if (!g_term_active || win_id != g_term.win_id || !(buttons & 0x01)) return;

    int cw = 0, ch = 250;
    if (gui_window_content_size(win_id, &cw, &ch) != 0) return;

    int rows = kterm_visible_rows(ch);
    int total = g_term.line_count;
    int max_scroll = total - rows;
    if (max_scroll <= 0) return;

    int track_x = cw - 12;
    int track_y = 10;
    int track_h = ch - 20;
    if (track_h < 20) track_h = 20;

    /* Yalnizca sagdaki kaydirma cubugu uzerindeki tiklama */
    if (x < track_x - 4 || x > track_x + 8) return;
    if (y < track_y || y >= track_y + track_h) return;

    int denom = track_h - 1;
    if (denom < 1) denom = 1;
    int rel = ((y - track_y) * max_scroll) / denom;
    int new_offset = max_scroll - rel;
    if (new_offset < 0) new_offset = 0;
    if (new_offset > max_scroll) new_offset = max_scroll;
    g_term.scroll_offset = new_offset;
}

static void kterm_on_key(int win_id, char ch, uint8_t scancode) {
    /* Tuşa basıldığı an imleci görünür yap ve blink zamanlayıcısını sıfırla */
    g_term.blink_timer = kclock_ms();

    /* YUKARI OK: onceki komutlari getir */
    if (scancode == 0x48) {
        if (g_term.cmd_history_pos > 0) {
            if (g_term.cmd_history_pos >= g_term.cmd_history_count) {
                k_strlcpy(g_term.cmd_draft, g_term.input_buf, INPUT_MAX);
            }
            g_term.cmd_history_pos--;
            k_strlcpy(g_term.input_buf, g_term.cmd_history[g_term.cmd_history_pos], INPUT_MAX);
            g_term.input_len = (int)k_strlen(g_term.input_buf);
        }
        return;
    }
    /* ASAGI OK: daha yeni komuta / yazilan taslaga don */
    if (scancode == 0x50) {
        if (g_term.cmd_history_pos < g_term.cmd_history_count) {
            g_term.cmd_history_pos++;
            if (g_term.cmd_history_pos >= g_term.cmd_history_count) {
                k_strlcpy(g_term.input_buf, g_term.cmd_draft, INPUT_MAX);
            } else {
                k_strlcpy(g_term.input_buf, g_term.cmd_history[g_term.cmd_history_pos], INPUT_MAX);
            }
            g_term.input_len = (int)k_strlen(g_term.input_buf);
        }
        return;
    }
    /* PageUp / PageDown: terminal gecmisinde sayfa kaydir */
    if (scancode == 0x49 || scancode == 0x51) {
        int cw = 0, content_h = 250;
        if (gui_window_content_size(win_id, &cw, &content_h) == 0) {
            int rows = kterm_visible_rows(content_h);
            kterm_set_scroll(win_id, (scancode == 0x49) ? rows : -rows);
        }
        return;
    }

    if (ch == '\n' || ch == '\r') {
        kterm_execute_command();
        return;
    }

    /* Yazmak gecmis gezinmesini bitirir ve en alt satira doner. */
    g_term.cmd_history_pos = g_term.cmd_history_count;
    g_term.scroll_offset = 0;

    if (ch == '\b') {
        if (g_term.input_len > 0) {
            g_term.input_buf[--g_term.input_len] = '\0';
        }
    } else if (ch >= 32 && ch <= 126 && g_term.input_len < INPUT_MAX - 1) {
        g_term.input_buf[g_term.input_len++] = ch;
        g_term.input_buf[g_term.input_len] = '\0';
    }
}

/* Cekirdek eski (2 argumanli) kanca yalnizca ch!=0 basilmalari iletiyor;
 * ok tuslari (ch=0) icin genisletilmis kancayi kullaniyoruz. */
static void kterm_on_key_ex(int win_id, char ch, uint8_t scancode, int pressed, uint8_t mods) {
    (void)mods;
    if (!pressed) return;
    kterm_on_key(win_id, ch, scancode);
}

/* ÇİZİM CALLBACK FONKSİYONU */
void kterm_draw_cb(gui_window_t *win, int cx, int cy, int cw, int ch) {
    (void)win;

    /* Modern Pastel Renk Paleti (Catppuccin Macchiato Havasında) */
    uint32_t bg_color     = graphics_rgb(24, 25, 38);   /* Derin Koyu Gri/Mavi Arka Plan */
    uint32_t path_color   = graphics_rgb(137, 220, 235); /* Açık Cyan Dizin Yolu */
    uint32_t prompt_color = graphics_rgb(166, 227, 161); /* Pastel Yeşil Prompt İkonu */
    uint32_t input_color  = graphics_rgb(202, 211, 245); /* Yumuşak Beyaz Metin */
    uint32_t cursor_color = graphics_rgb(245, 194, 231); /* Neon Pembe/Mor İmleç */

    /* 1. Arka planı temizle */
    graphics_fill_rect(cx, cy, cw, ch, bg_color);

    int margin_x = 10;
    int margin_y = 10;
    int line_height = 14;

    /* 2. Gorunur gecmis satirlari (scrollback + kaydirma) */
    int visible_rows = kterm_visible_rows(ch);
    int total = g_term.line_count;
    int max_scroll = total - visible_rows;
    if (max_scroll < 0) max_scroll = 0;
    if (g_term.scroll_offset > max_scroll) g_term.scroll_offset = max_scroll;
    if (g_term.scroll_offset < 0) g_term.scroll_offset = 0;

    int prompt_rel_y = ch - margin_y - line_height;
    int start_index = 0;
    int count_to_draw = 0;

    if (g_term.scroll_offset == 0 && total < visible_rows) {
        /* Az satir varsa eski gorunumu koru: prompt satirlarin hemen altinda */
        start_index = 0;
        count_to_draw = total;
        prompt_rel_y = margin_y + total * line_height;
    } else {
        start_index = total - visible_rows - g_term.scroll_offset;
        if (start_index < 0) start_index = 0;
        count_to_draw = total - start_index;
        if (count_to_draw > visible_rows) count_to_draw = visible_rows;
    }

    int draw_y = cy + margin_y;
    for (int i = 0; i < count_to_draw; i++) {
        const kterm_line_t *ln = &g_term.lines[start_index + i];
        ui_draw_text(ln->text, cx + margin_x, draw_y, ln->color, bg_color, 14.0f);
        draw_y += line_height;
    }

    /* Kaydirma cubugu: yalnizca gecmis gorunur alani asarsa */
    if (max_scroll > 0) {
        int track_x = cx + cw - 12;
        int track_y = cy + margin_y;
        int track_h = ch - margin_y * 2;
        if (track_h < 20) track_h = 20;
        int thumb_h = (track_h * visible_rows) / total;
        if (thumb_h < 20) thumb_h = 20;
        if (thumb_h > track_h) thumb_h = track_h;
        int thumb_y = track_y;
        thumb_y += ((track_h - thumb_h) * (max_scroll - g_term.scroll_offset)) / max_scroll;
        graphics_fill_rect(track_x, track_y, 4, track_h, graphics_rgb(42, 46, 64));
        graphics_draw_rounded_rect(track_x - 1, thumb_y, 6, thumb_h, 3, graphics_rgb(137, 220, 235));
    }

    int current_y = cy + prompt_rel_y;

    /* 3. Dinamik Prompt ve Kullanıcı Girdisi ([/ramfs] > ) */
    char prompt_dir[140];
    k_strlcpy(prompt_dir, "[", sizeof(prompt_dir));
    k_strlcat(prompt_dir, g_term.cwd_path, sizeof(prompt_dir));
    k_strlcat(prompt_dir, "] ", sizeof(prompt_dir));

    int dir_len = (int)k_strlen(prompt_dir);

    /* Dizin yolunu Cyan ile çiz */
    ui_draw_text(prompt_dir, cx + margin_x, current_y, path_color, bg_color, 14.0f);

    /* Ok işaretini Yeşil ile çiz */
    const char *arrow_str = "> ";
    int arrow_x = cx + margin_x + (dir_len * 8);
    ui_draw_text(arrow_str, arrow_x, current_y, prompt_color, bg_color, 14.0f);

    /* Kullanıcı Girdisini çiz */
    int input_x = arrow_x + (2 * 8); /* "> " 2 karakter = 16px */
    if (g_term.input_len > 0) {
        ui_draw_text(g_term.input_buf, input_x, current_y, input_color, bg_color, 14.0f);
    }

    /* 4. Dinamik ve Yanıp Sönen İmleç (Blinking I-Beam Cursor) */
    bool show_cursor = ((kclock_ms() - g_term.blink_timer) / 500) % 2 == 0;

    if (show_cursor) {
        int cursor_x = input_x + (g_term.input_len * 8);
        /* Modern 2px genişliğinde, 14px yüksekliğinde ince dik çubuk */
        graphics_fill_rect(cursor_x, current_y, 2, 14, cursor_color);
    }
}

static void kterm_on_close(int win_id) {
    (void)win_id;
    g_term_active = false;
}

void kterm_open(void) {
    if (g_term_active) return;

    int win = opa_window_create("Terminal", 440, 280, (void*)kterm_draw_cb);
    if (win < 0) return;

    g_term.win_id = win;
    g_term.input_len = 0;
    g_term.input_buf[0] = '\0';
    g_term.current_dir_node = ramfs_root();
    g_term.blink_timer = kclock_ms();
    g_run_depth = 0;
    k_strlcpy(g_term.cwd_path, "/", sizeof(g_term.cwd_path));

    g_term.line_count = 0;
    g_term.scroll_offset = 0;
    g_term.cmd_history_count = 0;
    g_term.cmd_history_pos = 0;
    g_term.cmd_draft[0] = '\0';
    for (int i = 0; i < TERM_SCROLLBACK; i++) {
        g_term.lines[i].text[0] = '\0';
        g_term.lines[i].color = graphics_rgb(202, 211, 245);
    }
    
    /* Karşılama Mesajları */
    kterm_append_line("KayaOS Terminal v1.0", graphics_rgb(137, 220, 235));
    kterm_append_line("Yardım için 'help' yazın.", graphics_rgb(140, 143, 161));

    gui_set_key_ex_callback(win, kterm_on_key_ex);
    gui_set_close_callback(win, kterm_on_close);
    gui_set_wheel_callback(win, kterm_on_wheel);
    gui_set_mouse_callback(win, kterm_on_mouse);

    g_term_active = true;
}

void kernel_panic(const char *reason) {
    /* 1. Renk Paleti */
    uint32_t bg_color   = graphics_rgb(160, 0, 0);     /* Koyu Kırmızı Arka Plan */
    uint32_t text_color = graphics_rgb(255, 255, 255); /* Beyaz Metin */

    /* 2. Dinamik Ekran Boyutunu Al */
    uint32_t w = graphics_width();
    uint32_t h = graphics_height();

    /* Çözünürlük henüz ilklendirilmemişse varsayılan değerlere düş */
    if (w == 0) w = 1024;
    if (h == 0) h = 768;

    /* Ekranı tamamen Kırmızı ile kapla */
    graphics_fill_rect(0, 0, (int)w, (int)h, bg_color); 

    /* 3. Başlık ve Hata Mesajını Çiz */
    ui_draw_text("========================================", 40, 40, text_color, bg_color, 14.0f);
    ui_draw_text("         *** KERNEL PANIC ***          ", 40, 60, text_color, bg_color, 14.0f);
    ui_draw_text("========================================", 40, 80, text_color, bg_color, 14.0f);

    ui_draw_text("KayaOS krıtik bir hata nedeniyle durduruldu.", 40, 120, text_color, bg_color, 14.0f);
    ui_draw_text("Sebep:", 40, 150, text_color, bg_color, 14.0f);
    
    if (reason && reason[0] != '\0') {
        ui_draw_text(reason, 110, 150, text_color, bg_color, 14.0f);
    } else {
        ui_draw_text("Bilinmeyen Hata", 110, 150, text_color, bg_color, 14.0f);
    }

    ui_draw_text("Sistemi yeniden baslatmak icin bilgisayari kapatin.", 40, 200, text_color, bg_color, 14.0f);

    /* 4. Arka bellekteki (backbuffer) çizimi VRAM'e fırlat */
    graphics_present();

    apic_delay_ms(1000);

    /* 5. Donanım kesmelerini (interrupts) kapat ve işlemciyi kilitle */
    __asm__ __volatile__("cli");
    for (;;) {
        __asm__ __volatile__("hlt");
    }
}