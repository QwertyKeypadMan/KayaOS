/* ==============================================================================
 * kterm.kapp -- KayaOS Ring3 terminal denemesi (salt-okunur prototip)
 * ------------------------------------------------------------------------------
 * Amac: cekirdek icindeki kterm.c terminalinin komut setinin bir bolumunu
 * .kapp altyapisina tasimak. Bu surum YALNIZCA mevcut libkaya API'lerini
 * kullanir; yeni cekirdek syscall'i eklenmemistir.
 *
 * Desteklenen komutlar:
 *   help, clear, version, pwd, cd, ls, cat, echo, tree, runapp, exit
 *
 * Kisayol: exit (veya pencereyi kapat) = cikis
 * ============================================================================== */
#include "kaya/libkaya.h"

#define WIN_W       620
#define WIN_H       420
#define CONTENT_W   (WIN_W - 2)
#define CONTENT_H   (WIN_H - 30)

#define HISTORY     128
#define LINE_MAX    76
#define INPUT_MAX   72
#define LINE_H      16
#define TOP_Y       74
#define HIST_ROWS   ((CONTENT_H - TOP_Y - 26) / LINE_H)

#define COL_BG       0x181926u
#define COL_PANEL    0x1E2030u
#define COL_INK      0xCAD3F5u
#define COL_DIM      0x8C8FA1u
#define COL_ACCENT   0x8B5CF6u
#define COL_PATH     0x89DCEBu
#define COL_PROMPT   0xA6E3A1u
#define COL_CURSOR   0xF5C2E7u
#define COL_ERROR    0xED8796u
#define COL_OK       0x22C55Eu
#define COL_WARN     0xFBBF24u

static char g_lines[HISTORY][LINE_MAX];
static uint32_t g_colors[HISTORY];
static int g_count = 0;

static char g_cwd[128] = "/";
static char g_input[INPUT_MAX + 1];
static int g_input_len = 0;
static int g_quit = 0;

/* --- Kucuk metin yardimcilari -------------------------------------------- */
static int streq(const char *a, const char *b) {
    if (a == 0 || b == 0) return 0;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static int slen(const char *s) {
    int n = 0;
    if (s == 0) return 0;
    while (s[n]) n++;
    return n;
}

static void scopy(char *dst, const char *src, int cap) {
    int i = 0;
    if (cap <= 0) return;
    if (src != 0) {
        while (src[i] && i < cap - 1) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static void sappend(char *dst, const char *src, int cap) {
    int l = slen(dst);
    int i = 0;
    if (l >= cap - 1) return;
    while (src != 0 && src[i] && l + i < cap - 1) {
        dst[l + i] = src[i];
        i++;
    }
    dst[l + i] = '\0';
}

static void schar(char *dst, char c, int cap) {
    int l = slen(dst);
    if (l < cap - 1) {
        dst[l] = c;
        dst[l + 1] = '\0';
    }
}

/* --- Gecmis tamponu ------------------------------------------------------- */
static void hist_add(const char *text, uint32_t color) {
    if (g_count >= HISTORY) {
        for (int i = 0; i < HISTORY - 1; i++) {
            for (int j = 0; j < LINE_MAX; j++) g_lines[i][j] = g_lines[i + 1][j];
            g_colors[i] = g_colors[i + 1];
        }
        g_count = HISTORY - 1;
    }
    scopy(g_lines[g_count], (text != 0) ? text : "", LINE_MAX);
    g_colors[g_count] = color;
    g_count++;
}

static void hist_clear(void) {
    g_count = 0;
    for (int i = 0; i < HISTORY; i++) g_lines[i][0] = '\0';
}

/* --- Yol cozumleme -------------------------------------------------------- */
/* cwd ve girdiden mutlak, normalize bir yol uretir ("." ve ".." cozulur). */
static void resolve_path(char *out, int cap, const char *cwd, const char *in) {
    char tmp[192];
    char segs[16][40];
    int n = 0;

    if (in == 0 || in[0] == '\0') {
        scopy(out, cwd, cap);
        return;
    }

    if (in[0] == '/') {
        scopy(tmp, in, sizeof(tmp));
    } else {
        int l;
        scopy(tmp, cwd, sizeof(tmp));
        l = slen(tmp);
        if (!(l == 1 && tmp[0] == '/')) sappend(tmp, "/", sizeof(tmp));
        sappend(tmp, in, sizeof(tmp));
    }

    int i = 0;
    while (tmp[i] != '\0') {
        char seg[40];
        int j = 0;
        while (tmp[i] == '/') i++;
        if (tmp[i] == '\0') break;
        while (tmp[i] != '\0' && tmp[i] != '/' && j < 39) {
            seg[j++] = tmp[i++];
        }
        while (tmp[i] != '\0' && tmp[i] != '/') i++; /* asiri uzun parca */
        seg[j] = '\0';

        if (streq(seg, ".")) continue;
        if (streq(seg, "..")) {
            if (n > 0) n--;
            continue;
        }
        if (n < 16) {
            scopy(segs[n], seg, 40);
            n++;
        }
    }

    out[0] = '\0';
    if (n == 0) {
        scopy(out, "/", cap);
    } else {
        for (int k = 0; k < n; k++) {
            sappend(out, "/", cap);
            sappend(out, segs[k], cap);
        }
    }
}

static int is_dir(const char *path) {
    kaya_stat_t st;
    if (kaya_stat(path, &st) != 0) return 0;
    return st.type == KAYA_FS_NODE_DIR;
}

/* --- Komutlar ------------------------------------------------------------- */
static void add_err(const char *msg) {
    hist_add(msg, COL_ERROR);
}

static int cmd_help(void) {
    hist_add("KayaOS kterm.kapp -- komutlar", COL_PATH);
    hist_add("  help           bu listeyi gosterir", COL_INK);
    hist_add("  clear          ekrani temizler", COL_INK);
    hist_add("  version        surum bilgisi", COL_INK);
    hist_add("  pwd            gecerli dizin", COL_INK);
    hist_add("  cd <dizin>     dizin degistirir", COL_INK);
    hist_add("  ls [dizin]     dizin listeler", COL_INK);
    hist_add("  cat <dosya>    dosya icerigini yazar", COL_INK);
    hist_add("  echo <metin>   metni yazar", COL_INK);
    hist_add("  tree [dizin]   dizin agacini gosterir", COL_INK);
    hist_add("  runapp <kapp> [arg...]  uygulama baslatir", COL_INK);
    hist_add("  touch <dosya>  bos dosya olusturur", COL_INK);
    hist_add("  write <dosya> <metin>   dosyayi yazar (uzerine)", COL_INK);
    hist_add("  append <dosya> <metin>  dosyaya ekler", COL_INK);
    hist_add("  mkdir <dizin>  dizin olusturur", COL_INK);
    hist_add("  rm <yol>       dosya/bos dizin siler", COL_INK);
    hist_add("  exit           terminali kapatir", COL_INK);
    hist_add("Not: RAMFS uzerinde yazar; salt-okunur komutlar da gecerli.", COL_DIM);
    return 0;
}

static int cmd_version(void) {
    hist_add("KayaOS kterm.kapp v0.1", COL_PATH);
    hist_add("Ring3 .kapp terminal denemesi (M8: RAMFS yazma destekli)", COL_DIM);
    return 0;
}

static int cmd_pwd(void) {
    hist_add(g_cwd, COL_INK);
    return 0;
}

static int cmd_cd(const char *arg) {
    char path[160];
    resolve_path(path, sizeof(path), g_cwd, (arg != 0 && arg[0] != '\0') ? arg : "/");
    if (!is_dir(path)) {
        add_err("cd: dizin bulunamadi");
        return -1;
    }
    scopy(g_cwd, path, sizeof(g_cwd));
    kaya_logf("[KTERM] cwd=%s", g_cwd);
    return 0;
}

static int cmd_ls(const char *arg) {
    char path[160];
    kaya_dirent_t de;
    int items = 0;

    resolve_path(path, sizeof(path), g_cwd, (arg != 0 && arg[0] != '\0') ? arg : g_cwd);
    if (!is_dir(path)) {
        add_err("ls: dizin degil veya bulunamadi");
        return -1;
    }

    for (int i = 0; ; i++) {
        int r = kaya_readdir(path, i, &de);
        char line[LINE_MAX];
        if (r < 0) {
            add_err("ls: okuma hatasi");
            return -1;
        }
        if (r == 0) break;

        if (de.type == KAYA_FS_NODE_DIR) {
            line[0] = '\0';
            sappend(line, "d  ", sizeof(line));
            sappend(line, de.name, sizeof(line));
            sappend(line, "/", sizeof(line));
            hist_add(line, COL_PATH);
        } else {
            char num[16];
            kaya_utoa(de.size, num);
            line[0] = '\0';
            sappend(line, "f  ", sizeof(line));
            sappend(line, de.name, sizeof(line));
            sappend(line, "  ", sizeof(line));
            sappend(line, num, sizeof(line));
            sappend(line, " B", sizeof(line));
            hist_add(line, COL_INK);
        }
        items++;
        if (items >= 48) {
            hist_add("... (liste kesildi)", COL_DIM);
            break;
        }
    }

    if (items == 0) hist_add("(bos dizin)", COL_DIM);
    return 0;
}

static int cmd_cat(const char *arg) {
    char path[160];
    char buf[257];
    char line[LINE_MAX];
    int ll = 0;
    int total = 0;
    int truncated = 0;
    int fd;

    if (arg == 0 || arg[0] == '\0') {
        add_err("cat: kullanim: cat <dosya>");
        return -1;
    }

    resolve_path(path, sizeof(path), g_cwd, arg);
    fd = kaya_open(path, KAYA_O_RDONLY);
    if (fd < 0) {
        add_err("cat: dosya bulunamadi");
        return -1;
    }

    for (;;) {
        int n = kaya_read(fd, buf, (int)sizeof(buf) - 1);
        if (n < 0) {
            add_err("cat: okuma hatasi");
            kaya_close(fd);
            return -1;
        }
        if (n == 0) break;

        for (int i = 0; i < n; i++) {
            char c = buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[ll] = '\0';
                hist_add(line, COL_INK);
                ll = 0;
                total++;
                if (total >= 64) {
                    truncated = 1;
                    break;
                }
            } else if (ll < LINE_MAX - 1) {
                line[ll++] = c;
            }
        }
        if (truncated) break;
    }
    kaya_close(fd);

    if (ll > 0 && !truncated) {
        line[ll] = '\0';
        hist_add(line, COL_INK);
        total++;
    }
    if (total == 0) hist_add("(bos dosya)", COL_DIM);
    if (truncated) hist_add("... (dosya kesildi)", COL_DIM);
    return 0;
}

static int cmd_echo(const char *arg) {
    hist_add((arg != 0) ? arg : "", COL_INK);
    return 0;
}

static int tree_rec(const char *path, int depth, int *shown) {
    kaya_dirent_t de;

    if (depth > 3 || *shown >= 48) return 0;

    for (int i = 0; ; i++) {
        int r = kaya_readdir(path, i, &de);
        char line[LINE_MAX];
        char child[160];
        if (r <= 0) return (r < 0) ? -1 : 0;

        line[0] = '\0';
        for (int k = 0; k < depth; k++) sappend(line, "  ", sizeof(line));
        sappend(line, de.name, sizeof(line));
        if (de.type == KAYA_FS_NODE_DIR) sappend(line, "/", sizeof(line));
        hist_add(line, (de.type == KAYA_FS_NODE_DIR) ? COL_PATH : COL_INK);
        (*shown)++;
        if (*shown >= 48) {
            hist_add("... (agac kesildi)", COL_DIM);
            return 0;
        }

        if (de.type == KAYA_FS_NODE_DIR) {
            scopy(child, path, sizeof(child));
            if (!(slen(child) == 1 && child[0] == '/')) sappend(child, "/", sizeof(child));
            sappend(child, de.name, sizeof(child));
            if (tree_rec(child, depth + 1, shown) < 0) return -1;
        }
    }
}

static int cmd_tree(const char *arg) {
    char path[160];
    int shown = 0;
    resolve_path(path, sizeof(path), g_cwd, (arg != 0 && arg[0] != '\0') ? arg : g_cwd);
    if (!is_dir(path)) {
        add_err("tree: dizin bulunamadi");
        return -1;
    }
    if (tree_rec(path, 0, &shown) < 0) {
        add_err("tree: okuma hatasi");
        return -1;
    }
    if (shown == 0) hist_add("(bos dizin)", COL_DIM);
    return 0;
}

/* --- M8: RAMFS yazma komutlari ------------------------------------------- */
static int cmd_touch(const char *arg) {
    char path[160];
    kaya_stat_t st;
    int fd;

    if (arg == 0 || arg[0] == '\0') {
        add_err("touch: kullanim: touch <dosya>");
        return -1;
    }

    resolve_path(path, sizeof(path), g_cwd, arg);
    if (is_dir(path)) {
        add_err("touch: hedef bir dizin");
        return -1;
    }

    fd = kaya_open(path, KAYA_O_WRONLY | KAYA_O_CREAT);
    if (fd < 0) {
        add_err("touch: dosya olusturulamadi");
        return -1;
    }
    kaya_close(fd);

    if (kaya_stat(path, &st) != 0) {
        add_err("touch: dosya dogrulanamadi");
        return -1;
    }
    kaya_logf("[KTERM] file=%s size=%u mode=touch", path, (unsigned)st.size);

    {
        char line[LINE_MAX];
        line[0] = '\0';
        sappend(line, "olusturuldu: ", sizeof(line));
        sappend(line, path, sizeof(line));
        hist_add(line, COL_OK);
    }
    return 0;
}

static int cmd_write(const char *arg, int append) {
    char path[160];
    char name[96];
    const char *p = arg;
    const char *text;
    int ni = 0;
    int fd;
    int written = 0;
    kaya_stat_t st;
    uint32_t flags;

    if (arg == 0 || arg[0] == '\0') {
        add_err(append ? "append: kullanim: append <dosya> <metin>"
                       : "write: kullanim: write <dosya> <metin>");
        return -1;
    }

    while (*p != '\0' && *p != ' ' && ni < (int)sizeof(name) - 1) {
        name[ni++] = *p++;
    }
    name[ni] = '\0';
    while (*p == ' ') p++;
    text = p;

    resolve_path(path, sizeof(path), g_cwd, name);
    if (is_dir(path)) {
        add_err("write: hedef bir dizin");
        return -1;
    }

    flags = KAYA_O_WRONLY | KAYA_O_CREAT | (append ? KAYA_O_APPEND : KAYA_O_TRUNC);
    fd = kaya_open(path, (int)flags);
    if (fd < 0) {
        add_err("write: dosya acilamadi");
        return -1;
    }

    if (text[0] != '\0') {
        written = kaya_write(fd, text, slen(text));
        if (written < 0) {
            kaya_close(fd);
            add_err("write: yazma hatasi");
            return -1;
        }
    }
    kaya_close(fd);

    if (kaya_stat(path, &st) != 0) {
        add_err("write: dosya dogrulanamadi");
        return -1;
    }
    kaya_logf("[KTERM] file=%s size=%u mode=%s", path, (unsigned)st.size,
              append ? "append" : "write");

    {
        char line[LINE_MAX];
        char num[16];
        line[0] = '\0';
        sappend(line, append ? "eklendi: " : "yazildi: ", sizeof(line));
        sappend(line, path, sizeof(line));
        sappend(line, "  ", sizeof(line));
        kaya_utoa((uint32_t)st.size, num);
        sappend(line, num, sizeof(line));
        sappend(line, " B", sizeof(line));
        hist_add(line, COL_OK);
    }
    return 0;
}

static int cmd_mkdir(const char *arg) {
    char path[160];
    int rc;

    if (arg == 0 || arg[0] == '\0') {
        add_err("mkdir: kullanim: mkdir <dizin>");
        return -1;
    }

    resolve_path(path, sizeof(path), g_cwd, arg);
    rc = kaya_mkdir(path);
    kaya_logf("[KTERM] mkdir path=%s rc=%d", path, rc);
    if (rc < 0) {
        add_err("mkdir: olusturulamadi (zaten var veya gecersiz)");
        return -1;
    }

    {
        char line[LINE_MAX];
        line[0] = '\0';
        sappend(line, "dizin olusturuldu: ", sizeof(line));
        sappend(line, path, sizeof(line));
        hist_add(line, COL_OK);
    }
    return 0;
}

static int cmd_rm(const char *arg) {
    char path[160];
    kaya_stat_t st;
    int rc;
    int gone;

    if (arg == 0 || arg[0] == '\0') {
        add_err("rm: kullanim: rm <dosya|dizin>");
        return -1;
    }

    resolve_path(path, sizeof(path), g_cwd, arg);
    if (slen(path) == 1 && path[0] == '/') {
        add_err("rm: kok dizin silinemez");
        return -1;
    }

    rc = kaya_remove(path);
    gone = (kaya_stat(path, &st) != 0) ? 1 : 0;
    kaya_logf("[KTERM] rm path=%s rc=%d gone=%d", path, rc, gone);
    if (rc < 0) {
        add_err("rm: silinemedi (yok veya dolu dizin)");
        return -1;
    }

    {
        char line[LINE_MAX];
        line[0] = '\0';
        sappend(line, "silindi: ", sizeof(line));
        sappend(line, path, sizeof(line));
        hist_add(line, COL_OK);
    }
    return 0;
}

static int cmd_runapp(const char *arg) {
    char path[128];
    char line[LINE_MAX];
    const char *p = arg;
    int pi = 0;
    int pid;

    if (arg == 0 || arg[0] == '\0') {
        add_err("runapp: kullanim: runapp <dosya.kapp> [arg...]");
        return -1;
    }

    while (*p != '\0' && *p != ' ' && pi < (int)sizeof(path) - 1) {
        path[pi++] = *p++;
    }
    path[pi] = '\0';
    while (*p == ' ') p++;

    pid = kaya_spawn(path, (*p != '\0') ? p : 0);
    kaya_logf("[KTERM] spawn path=%s pid=%d", path, pid);
    if (pid < 0) {
        add_err("runapp: baslatilamadi");
        return -1;
    }

    line[0] = '\0';
    sappend(line, "baslatildi: ", sizeof(line));
    sappend(line, path, sizeof(line));
    sappend(line, " pid=", sizeof(line));
    {
        char num[16];
        kaya_utoa((uint32_t)pid, num);
        sappend(line, num, sizeof(line));
    }
    hist_add(line, COL_OK);
    return 0;
}

/* cmd/arg ayristirip calistirir. 0 basarili, -1 hata. */
static int dispatch(char *line) {
    char *cmd = line;
    char *arg;
    char *p;

    while (*cmd == ' ') cmd++;
    if (*cmd == '\0') return 0;

    p = cmd;
    while (*p != '\0' && *p != ' ') p++;
    if (*p == ' ') {
        *p = '\0';
        arg = p + 1;
        while (*arg == ' ') arg++;
    } else {
        arg = p;
    }

    if (streq(cmd, "help")) return cmd_help();
    if (streq(cmd, "version")) return cmd_version();
    if (streq(cmd, "pwd")) return cmd_pwd();
    if (streq(cmd, "cd")) return cmd_cd(arg);
    if (streq(cmd, "ls")) return cmd_ls(arg);
    if (streq(cmd, "cat")) return cmd_cat(arg);
    if (streq(cmd, "echo")) return cmd_echo(arg);
    if (streq(cmd, "tree")) return cmd_tree(arg);
    if (streq(cmd, "touch")) return cmd_touch(arg);
    if (streq(cmd, "write")) return cmd_write(arg, 0);
    if (streq(cmd, "append")) return cmd_write(arg, 1);
    if (streq(cmd, "mkdir")) return cmd_mkdir(arg);
    if (streq(cmd, "rm")) return cmd_rm(arg);
    if (streq(cmd, "runapp")) return cmd_runapp(arg);
    if (streq(cmd, "clear")) {
        hist_clear();
        return 0;
    }
    if (streq(cmd, "exit")) {
        g_quit = 1;
        return 0;
    }

    add_err("bilinmeyen komut");
    return -1;
}

static void execute_input(void) {
    char line[INPUT_MAX + 8];
    char cmd_copy[INPUT_MAX + 8];
    char prompt[LINE_MAX];
    int before;
    int rc;

    if (g_input_len == 0) return;

    /* Gecmise "[cwd] > komut" satiri ekle. */
    prompt[0] = '\0';
    sappend(prompt, "[", sizeof(prompt));
    sappend(prompt, g_cwd, sizeof(prompt));
    sappend(prompt, "] > ", sizeof(prompt));
    sappend(prompt, g_input, sizeof(prompt));
    hist_add(prompt, COL_INK);

    scopy(line, g_input, sizeof(line));
    scopy(cmd_copy, line, sizeof(cmd_copy));

    before = g_count;
    rc = dispatch(line);
    {
        char first[32];
        int i = 0;
        while (cmd_copy[i] != '\0' && cmd_copy[i] != ' ' && i < 31) {
            first[i] = cmd_copy[i];
            i++;
        }
        first[i] = '\0';
        kaya_logf("[KTERM] cmd=%s out=%d rc=%d total=%d", first,
                  g_count - before, rc, g_count);
    }

    g_input_len = 0;
    g_input[0] = '\0';
}

/* --- Cizim ---------------------------------------------------------------- */
static void draw_window(int win) {
    int rows = HIST_ROWS;
    int start;
    int y;
    uint32_t now_ms = 0;
    kaya_timeval_t tv;
    char prompt_dir[LINE_MAX];
    char line[LINE_MAX];

    if (rows < 4) rows = 4;
    if (rows > 24) rows = 24;

    kaya_win_rect(win, 0, 0, CONTENT_W, CONTENT_H, COL_BG);
    kaya_win_rect(win, 0, 0, CONTENT_W, 2, COL_ACCENT);

    kaya_win_text_ft(win, 14, 12, "kterm.kapp -- Ring3 terminal", COL_INK, COL_BG, 160);
    kaya_win_text_ft(win, 15, 36, "salt-okunur prototip: help, ls, cat, cd, tree, runapp",
                     COL_DIM, COL_BG, 100);
    kaya_win_line(win, 12, 62, CONTENT_W - 13, 62, COL_ACCENT);

    start = (g_count > rows) ? (g_count - rows) : 0;
    y = TOP_Y;
    for (int i = start; i < g_count; i++) {
        kaya_win_text_ft(win, 14, y, g_lines[i], g_colors[i], COL_BG, 130);
        y += LINE_H;
    }

    /* Prompt: [cwd] > girdi + yanip sonen imlec */
    prompt_dir[0] = '\0';
    sappend(prompt_dir, "[", sizeof(prompt_dir));
    sappend(prompt_dir, g_cwd, sizeof(prompt_dir));
    sappend(prompt_dir, "] ", sizeof(prompt_dir));

    {
        int px = 14;
        int py = TOP_Y + rows * LINE_H + 4;

        kaya_win_text_ft(win, px, py, prompt_dir, COL_PATH, COL_BG, 130);
        px += kaya_win_text_ft_width(prompt_dir, 130);
        kaya_win_text_ft(win, px, py, "> ", COL_PROMPT, COL_BG, 130);
        px += kaya_win_text_ft_width("> ", 130);

        if (g_input_len > 0) {
            kaya_win_text_ft(win, px, py, g_input, COL_INK, COL_BG, 130);
        }

        if (kaya_get_time(&tv) == 0) {
            now_ms = (uint32_t)tv.tv_sec * 1000u + (uint32_t)(tv.tv_usec / 1000);
        }
        if (((now_ms / 500u) & 1u) == 0u) {
            px += kaya_win_text_ft_width(g_input, 130);
            kaya_win_rect(win, px, py + 1, 2, 13, COL_CURSOR);
        }
    }

    /* Alt durum satiri */
    line[0] = '\0';
    sappend(line, "satir=", sizeof(line));
    {
        char num[16];
        kaya_utoa((uint32_t)g_count, num);
        sappend(line, num, sizeof(line));
    }
    sappend(line, "  cikis: exit", sizeof(line));
    kaya_win_text_ft(win, CONTENT_W - 118, CONTENT_H - 12, line, COL_DIM, COL_BG, 90);
}

/* --- Olaylar -------------------------------------------------------------- */
static void handle_key(int ch) {
    if (ch == '\n' || ch == '\r') {
        execute_input();
    } else if (ch == '\b') {
        if (g_input_len > 0) {
            g_input_len--;
            g_input[g_input_len] = '\0';
        }
    } else if (ch == 27) {
        g_input_len = 0;
        g_input[0] = '\0';
    } else if (ch >= 32 && ch <= 126 && g_input_len < INPUT_MAX) {
        g_input[g_input_len++] = (char)ch;
        g_input[g_input_len] = '\0';
    }
}

int main(void) {
    int win = kaya_win_create("kterm.kapp", WIN_W, WIN_H);
    if (win < 0) {
        kaya_logf("[KTERM] pencere acilamadi rc=%d", win);
        return 20;
    }

    kaya_logf("[KTERM] start pid=%d win=%d", kaya_getpid(), win);

    hist_add("KayaOS kterm.kapp v0.1", COL_PATH);
    hist_add("Ring3 terminal denemesi. Yardim icin 'help'.", COL_DIM);
    kaya_logf("[KTERM] READY");

    while (!g_quit && kaya_win_alive(win)) {
        kwin_event_t ev;
        while (kaya_win_poll(win, &ev) == 1) {
            if (ev.type == KWIN_EV_KEY && ev.pressed) {
                handle_key(ev.ch);
            } else if (ev.type == KWIN_EV_CLOSE) {
                g_quit = 1;
            }
        }

        if (g_quit) break;

        kaya_win_begin(win);
        draw_window(win);
        kaya_win_end(win);

        kaya_sleep_ms(16);
    }

    kaya_win_destroy(win);
    kaya_logf("[KTERM] exit");
    return 0;
}
