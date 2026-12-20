
#include "kernel/ramfs.h"
#include "kernel/assets.h"
 
#include "kernel/kstring.h"
 
static ramfs_node_t nodes[RAMFS_MAX_NODES];
 
static bool valid_node(int node_id)
{
    return node_id >= 0 && node_id < RAMFS_MAX_NODES && nodes[node_id].used;
}
 
static int read_component(const char **cursor, char *out)
{
    const char *p = *cursor;
    while (*p == '/') {
        p++;
    }
 
    if (*p == '\0') {
        *cursor = p;
        out[0] = '\0';
        return 0;
    }
 
    size_t length = 0;
    while (p[length] != '\0' && p[length] != '/') {
        if (length >= RAMFS_NAME_MAX) {
            return RAMFS_ERR_BAD_NAME;
        }
        out[length] = p[length];
        length++;
    }
 
    out[length] = '\0';
    *cursor = p + length;
    return 1;
}
 
static bool bad_name(const char *name)
{
    return name[0] == '\0' || k_streq(name, ".") || k_streq(name, "..");
}
 
int ramfs_find_child(int parent, const char *name)
{
    if (!valid_node(parent) || nodes[parent].type != RAMFS_NODE_DIR) {
        return RAMFS_ERR_NOT_DIR;
    }
 
    int child = nodes[parent].first_child;
    while (child >= 0) {
        if (k_streq(nodes[child].name, name)) {
            return child;
        }
        child = nodes[child].next_sibling;
    }
 
    return RAMFS_ERR_NOT_FOUND;
}
 
static void link_child(int parent, int child)
{
    nodes[child].next_sibling = -1;
 
    if (nodes[parent].first_child < 0) {
        nodes[parent].first_child = child;
        return;
    }
 
    int cursor = nodes[parent].first_child;
    while (nodes[cursor].next_sibling >= 0) {
        cursor = nodes[cursor].next_sibling;
    }
    nodes[cursor].next_sibling = child;
}
 
static int create_node(int parent, ramfs_node_type_t type, const char *name)
{
    if (!valid_node(parent) || nodes[parent].type != RAMFS_NODE_DIR) {
        return RAMFS_ERR_NOT_DIR;
    }
 
    if (bad_name(name) || k_strlen(name) > RAMFS_NAME_MAX) {
        return RAMFS_ERR_BAD_NAME;
    }
 
    if (ramfs_find_child(parent, name) >= 0) {
        return RAMFS_ERR_EXISTS;
    }
 
    for (int i = 0; i < RAMFS_MAX_NODES; i++) {
        if (!nodes[i].used) {
            nodes[i].used = true;
            nodes[i].type = type;
            k_strlcpy(nodes[i].name, name, sizeof(nodes[i].name));
            nodes[i].parent = parent;
            nodes[i].first_child = -1;
            nodes[i].next_sibling = -1;
            nodes[i].size = 0;
            nodes[i].data[0] = '\0';
            link_child(parent, i);
            return i;
        }
    }
 
    return RAMFS_ERR_FULL;
}
 
static int parent_for_path(int cwd, const char *path, char *basename)
{
    if (path == 0 || path[0] == '\0') {
        return RAMFS_ERR_BAD_NAME;
    }
 
    int current = path[0] == '/' ? 0 : cwd;
    const char *cursor = path;
    char component[RAMFS_NAME_MAX + 1];
    bool saw_component = false;
 
    for (;;) {
        int result = read_component(&cursor, component);
        if (result < 0) {
            return result;
        }
 
        if (result == 0) {
            return saw_component ? RAMFS_ERR_BAD_NAME : RAMFS_ERR_BAD_NAME;
        }
 
        saw_component = true;
 
        const char *lookahead = cursor;
        while (*lookahead == '/') {
            lookahead++;
        }
        bool is_last = *lookahead == '\0';
 
        if (is_last) {
            if (bad_name(component)) {
                return RAMFS_ERR_BAD_NAME;
            }
            k_strlcpy(basename, component, RAMFS_NAME_MAX + 1);
            return current;
        }
 
        if (k_streq(component, ".")) {
            continue;
        }
 
        if (k_streq(component, "..")) {
            current = nodes[current].parent;
            continue;
        }
 
        int child = ramfs_find_child(current, component);
        if (child < 0) {
            return child;
        }
 
        if (nodes[child].type != RAMFS_NODE_DIR) {
            return RAMFS_ERR_NOT_DIR;
        }
 
        current = child;
    }
}
 
void ramfs_init(void)
{
    for (int i = 0; i < RAMFS_MAX_NODES; i++) {
        nodes[i].used = false;
        nodes[i].first_child = -1;
        nodes[i].next_sibling = -1;
    }

    nodes[0].used = true;
    nodes[0].type = RAMFS_NODE_DIR;
    k_strlcpy(nodes[0].name, "/", sizeof(nodes[0].name));
    nodes[0].parent = 0;
    nodes[0].first_child = -1;
    nodes[0].next_sibling = -1;
    nodes[0].size = 0;
    nodes[0].data[0] = '\0';

    /* -------------------------------------------------------------
     * KAYAOS YENİ DİZİN HİYERARŞİSİ
     * ------------------------------------------------------------- */

    // 1. Boot Katmanı
    ramfs_mkdir(0, "/Boot");
    ramfs_mkdir(0, "/Boot/grub");

    // 2. System Katmanı (Sistem Bileşenleri)
    ramfs_mkdir(0, "/System");
    ramfs_mkdir(0, "/System/Core");
    ramfs_mkdir(0, "/System/Drivers");
    ramfs_mkdir(0, "/System/Main");

    // 3. Userspace Katmanı (Kullanıcı & Uygulama Alanı)
    ramfs_mkdir(0, "/Userspace");
    ramfs_mkdir(0, "/Userspace/user");
    ramfs_mkdir(0, "/Userspace/Apps");
    ramfs_mkdir(0, "/Userspace/Data");
    ramfs_mkdir(0, "/Userspace/Desktop");

    /* -------------------------------------------------------------
     * VARSAYILAN SİSTEM DOSYALARI
     * ------------------------------------------------------------- */

    ramfs_write_file(0, "/System/Main/README.txt",
        "Welcome to KayaOS Hybrid Architecture.\n"
        "System binaries reside in /System, user applications in /Userspace/Apps.\n",
        false);

    ramfs_write_file(0, "/Userspace/Data/motd",
        "KayaOS boots into a tiny custom shell backed by a writable RAM filesystem.\n",
        false);

    ramfs_write_file(0, "/Userspace/Data/test.op",
        "# KayaOS operation program\n"
        "echo Running test.op\n"
        "echo This message came from a .op program file.\n"
        "write /Userspace/Data/test-output.txt test.op created this file\n"
        "cat /Userspace/Data/test-output.txt\n",
        false);

    ramfs_write_file(0, "/Userspace/Desktop/test.opa",
        "WINDOW Ornek Uygulama\n"
        "TEXT Merhaba KayaOS!\n"
        "BUTTON Tikla Bana\n"
        "TEXTBOX Metin giriniz...\n"
        "NOTIFY \"Çizim dosyası yüklendi\"\n",
        false);

    /* M9: filemanager.kapp zip cikartma demosu. */
    const asset_t *demo_zip = asset_find("demo.zip");
    if (demo_zip != NULL && demo_zip->data != NULL && demo_zip->size > 0) {
        ramfs_write_binary(0, "/Userspace/Desktop/demo.zip",
                           demo_zip->data, demo_zip->size, false);
    }

    /* Ring3 test uygulamasi: derleme sirasinda assets/hello.elf olarak
     * gomulur ve hem kokte hem /Userspace/Apps altinda gorunur. */
    const asset_t *hello = asset_find("hello.elf");
    if (hello != NULL && hello->data != NULL && hello->size > 0) {
        ramfs_write_binary(0, "/hello.elf", hello->data, hello->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/hello.elf", hello->data, hello->size, false);
    }

    /* M2: ilk gercek Ring3 uygulamasi (.kapp). */
    const asset_t *kmon = asset_find("kmon.kapp");
    if (kmon != NULL && kmon->data != NULL && kmon->size > 0) {
        ramfs_write_binary(0, "/kmon.kapp", kmon->data, kmon->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kmon.kapp", kmon->data, kmon->size, false);
    }

    /* M3: ilk gercek GUI uygulamasi (.kapp). */
    const asset_t *kpanel = asset_find("kpanel.kapp");
    if (kpanel != NULL && kpanel->data != NULL && kpanel->size > 0) {
        ramfs_write_binary(0, "/kpanel.kapp", kpanel->data, kpanel->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kpanel.kapp", kpanel->data, kpanel->size, false);
    }

    /* M4: piksel canvas + FreeType cizim demosu. */
    const asset_t *kcanvas = asset_find("kcanvas.kapp");
    if (kcanvas != NULL && kcanvas->data != NULL && kcanvas->size > 0) {
        ramfs_write_binary(0, "/kcanvas.kapp", kcanvas->data, kcanvas->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kcanvas.kapp", kcanvas->data, kcanvas->size, false);
    }

    /* M5: kapp Runtime v2 demosu ve spawn/wait test cocugu. */
    const asset_t *kruntime = asset_find("kruntime.kapp");
    if (kruntime != NULL && kruntime->data != NULL && kruntime->size > 0) {
        ramfs_write_binary(0, "/kruntime.kapp", kruntime->data, kruntime->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kruntime.kapp", kruntime->data, kruntime->size, false);
    }
    const asset_t *kchild = asset_find("kchild.kapp");
    if (kchild != NULL && kchild->data != NULL && kchild->size > 0) {
        ramfs_write_binary(0, "/kchild.kapp", kchild->data, kchild->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kchild.kapp", kchild->data, kchild->size, false);
    }

    /* M6: dinamik bellek (brk/mmap) dogrulama uygulamasi. */
    const asset_t *kmem = asset_find("kmem.kapp");
    if (kmem != NULL && kmem->data != NULL && kmem->size > 0) {
        ramfs_write_binary(0, "/kmem.kapp", kmem->data, kmem->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kmem.kapp", kmem->data, kmem->size, false);
    }

    /* M7: demand paging + guard page + paylasimli bellek uygulamasi. */
    const asset_t *kshm = asset_find("kshm.kapp");
    if (kshm != NULL && kshm->data != NULL && kshm->size > 0) {
        ramfs_write_binary(0, "/kshm.kapp", kshm->data, kshm->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kshm.kapp", kshm->data, kshm->size, false);
    }

    /* M8 denemesi: Ring3 terminal uygulamasi (salt-okunur prototip). */
    const asset_t *kterm = asset_find("kterm.kapp");
    if (kterm != NULL && kterm->data != NULL && kterm->size > 0) {
        ramfs_write_binary(0, "/kterm.kapp", kterm->data, kterm->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/kterm.kapp", kterm->data, kterm->size, false);
    }

    /* M9: dosya yoneticisi Ring3 uygulamasi (PNG + fare + zip). */
    const asset_t *filemanager = asset_find("filemanager.kapp");
    if (filemanager != NULL && filemanager->data != NULL && filemanager->size > 0) {
        ramfs_write_binary(0, "/filemanager.kapp", filemanager->data, filemanager->size, false);
        ramfs_write_binary(0, "/Userspace/Apps/filemanager.kapp", filemanager->data, filemanager->size, false);
    }

    /* M2 negatif test dosyalari: .kapp dogrulama yollarini denemek icin.
     * Gercek uygulama degildir; yalnizca `runapp` hata isleyisini test eder. */
    static const unsigned char bad_magic_kapp[64] = { 0 };
    ramfs_write_binary(0, "/bad_magic.kapp", bad_magic_kapp,
                       sizeof(bad_magic_kapp), false);

    /* Gecerli imza, desteklenmeyen surum (2) -- surum kontrolunu test eder. */
    static const unsigned char bad_version_kapp[64] = {
        'K', 'A', 'P', 'P', 2, 0, 1, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
        0, 0, 0, 0,
    };
    ramfs_write_binary(0, "/bad_version.kapp", bad_version_kapp,
                       sizeof(bad_version_kapp), false);
}

int ramfs_root(void)
{
    return 0;
}
 
const ramfs_node_t *ramfs_get(int node_id)
{
    if (!valid_node(node_id)) {
        return 0;
    }
    return &nodes[node_id];
}
 
int ramfs_resolve(int cwd, const char *path)
{
    if (!valid_node(cwd) || nodes[cwd].type != RAMFS_NODE_DIR) {
        return RAMFS_ERR_NOT_DIR;
    }
 
    if (path == 0 || path[0] == '\0') {
        return cwd;
    }
 
    int current = path[0] == '/' ? 0 : cwd;
    const char *cursor = path;
    char component[RAMFS_NAME_MAX + 1];
 
    for (;;) {
        int result = read_component(&cursor, component);
        if (result < 0) {
            return result;
        }
 
        if (result == 0) {
            return current;
        }
 
        if (k_streq(component, ".")) {
            continue;
        }
 
        if (k_streq(component, "..")) {
            current = nodes[current].parent;
            continue;
        }
 
        if (nodes[current].type != RAMFS_NODE_DIR) {
            return RAMFS_ERR_NOT_DIR;
        }
 
        int child = ramfs_find_child(current, component);
        if (child < 0) {
            return child;
        }
 
        current = child;
    }
}
 
int ramfs_mkdir(int cwd, const char *path)
{
    char name[RAMFS_NAME_MAX + 1];
    int parent = parent_for_path(cwd, path, name);
    if (parent < 0) {
        return parent;
    }
    return create_node(parent, RAMFS_NODE_DIR, name);
}
 
int ramfs_touch(int cwd, const char *path)
{
    char name[RAMFS_NAME_MAX + 1];
    int parent = parent_for_path(cwd, path, name);
    if (parent < 0) {
        return parent;
    }
 
    int existing = ramfs_find_child(parent, name);
    if (existing >= 0) {
        return nodes[existing].type == RAMFS_NODE_FILE ? existing : RAMFS_ERR_IS_DIR;
    }
 
    return create_node(parent, RAMFS_NODE_FILE, name);
}
 
int ramfs_write_file(int cwd, const char *path, const char *data, bool append)
{
    char name[RAMFS_NAME_MAX + 1];
    int parent = parent_for_path(cwd, path, name);
    if (parent < 0) {
        return parent;
    }
 
    int file = ramfs_find_child(parent, name);
    if (file == RAMFS_ERR_NOT_FOUND) {
        file = create_node(parent, RAMFS_NODE_FILE, name);
    }
 
    if (file < 0) {
        return file;
    }
 
    if (nodes[file].type != RAMFS_NODE_FILE) {
        return RAMFS_ERR_IS_DIR;
    }
 
    size_t input_size = k_strlen(data);
    if (append) {
        if (nodes[file].size + input_size > RAMFS_FILE_CAPACITY) {
            return RAMFS_ERR_TOO_BIG;
        }
        k_memcpy(nodes[file].data + nodes[file].size, data, input_size);
        nodes[file].size += input_size;
        nodes[file].data[nodes[file].size] = '\0';
        return file;
    }
 
    if (input_size > RAMFS_FILE_CAPACITY) {
        return RAMFS_ERR_TOO_BIG;
    }
 
    k_memcpy(nodes[file].data, data, input_size);
    nodes[file].size = input_size;
    nodes[file].data[nodes[file].size] = '\0';
    return file;
}

/* Binary-safe yazma: NUL bayti icerebilen veriler icin (resim, arsiv
 * icerigi, ELF vb). ramfs_write_file'in aksine k_strlen kullanmaz,
 * caller'in verdigi len parametresine gore kopyalar. */
int ramfs_write_binary(int cwd, const char *path, const void *data, size_t len, bool append)
{
    char name[RAMFS_NAME_MAX + 1];
    int parent = parent_for_path(cwd, path, name);
    if (parent < 0) {
        return parent;
    }

    int file = ramfs_find_child(parent, name);
    if (file == RAMFS_ERR_NOT_FOUND) {
        file = create_node(parent, RAMFS_NODE_FILE, name);
    }

    if (file < 0) {
        return file;
    }

    if (nodes[file].type != RAMFS_NODE_FILE) {
        return RAMFS_ERR_IS_DIR;
    }

    if (append) {
        if (nodes[file].size + len > RAMFS_FILE_CAPACITY) {
            return RAMFS_ERR_TOO_BIG;
        }
        k_memcpy(nodes[file].data + nodes[file].size, data, len);
        nodes[file].size += len;
        if (nodes[file].size <= RAMFS_FILE_CAPACITY) {
            nodes[file].data[nodes[file].size] = '\0';
        }
        return file;
    }

    if (len > RAMFS_FILE_CAPACITY) {
        return RAMFS_ERR_TOO_BIG;
    }

    k_memcpy(nodes[file].data, data, len);
    nodes[file].size = len;
    nodes[file].data[nodes[file].size] = '\0';
    return file;
}

int ramfs_remove(int cwd, const char *path)
{
    int target = ramfs_resolve(cwd, path);
    if (target < 0) {
        return target;
    }
 
    if (target == 0) {
        return RAMFS_ERR_ROOT;
    }
 
    if (nodes[target].type == RAMFS_NODE_DIR && nodes[target].first_child >= 0) {
        return RAMFS_ERR_NOT_EMPTY;
    }
 
    int parent = nodes[target].parent;
    int child = nodes[parent].first_child;
    int previous = -1;
 
    while (child >= 0) {
        if (child == target) {
            if (previous < 0) {
                nodes[parent].first_child = nodes[child].next_sibling;
            } else {
                nodes[previous].next_sibling = nodes[child].next_sibling;
            }
 
            k_memset(&nodes[child], 0, sizeof(nodes[child]));
            return 0;
        }
 
        previous = child;
        child = nodes[child].next_sibling;
    }
 
    return RAMFS_ERR_NOT_FOUND;
}
 
static void append_text(char *out, size_t out_size, const char *text)
{
    size_t used = k_strlen(out);
    if (used >= out_size) {
        return;
    }
    k_strlcpy(out + used, text, out_size - used);
}
 
void ramfs_path(int node_id, char *out, size_t out_size)
{
    if (out_size == 0) {
        return;
    }
 
    out[0] = '\0';
 
    if (!valid_node(node_id)) {
        k_strlcpy(out, "?", out_size);
        return;
    }
 
    if (node_id == 0) {
        k_strlcpy(out, "/", out_size);
        return;
    }
 
    int chain[RAMFS_MAX_NODES];
    int count = 0;
    int cursor = node_id;
 
    while (cursor != 0 && count < RAMFS_MAX_NODES) {
        chain[count++] = cursor;
        cursor = nodes[cursor].parent;
    }
 
    for (int i = count - 1; i >= 0; i--) {
        append_text(out, out_size, "/");
        append_text(out, out_size, nodes[chain[i]].name);
    }
}
 
const char *ramfs_error(int error)
{
    switch (error) {
    case RAMFS_ERR_NOT_FOUND:
        return "not found";
    case RAMFS_ERR_EXISTS:
        return "already exists";
    case RAMFS_ERR_FULL:
        return "filesystem is full";
    case RAMFS_ERR_BAD_NAME:
        return "bad name";
    case RAMFS_ERR_NOT_DIR:
        return "not a directory";
    case RAMFS_ERR_IS_DIR:
        return "is a directory";
    case RAMFS_ERR_NOT_EMPTY:
        return "directory is not empty";
    case RAMFS_ERR_TOO_BIG:
        return "file is too large";
    case RAMFS_ERR_ROOT:
        return "cannot remove root";
    default:
        return "unknown error";
    }
}
 
size_t ramfs_used_nodes(void)
{
    size_t used = 0;
    for (int i = 0; i < RAMFS_MAX_NODES; i++) {
        if (nodes[i].used) {
            used++;
        }
    }
    return used;
}
 
size_t ramfs_total_nodes(void)
{
    return RAMFS_MAX_NODES;
}
 
size_t ramfs_used_bytes(void)
{
    size_t used = 0;
    for (int i = 0; i < RAMFS_MAX_NODES; i++) {
        if (nodes[i].used && nodes[i].type == RAMFS_NODE_FILE) {
            used += nodes[i].size;
        }
    }
    return used;
}
 
size_t ramfs_total_bytes(void)
{
    return RAMFS_MAX_NODES * RAMFS_FILE_CAPACITY;
}
 
