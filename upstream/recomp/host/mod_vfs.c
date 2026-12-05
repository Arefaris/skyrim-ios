#include "mod_vfs.h"
#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct VFSFileEntry {
    char *key_lower;
    char *real_path;
    time_t virtual_mtime;
    struct VFSFileEntry *next;
} VFSFileEntry;

typedef struct VFSDirNode {
    char *key_lower;
    char *real_path;
    ModVFSDirEntry *entries;
    size_t count;
    size_t cap;
    struct VFSDirNode *next;
} VFSDirNode;

typedef struct VFSChildRef {
    char *composite_lower; // "<dir_lower>\x1f<child_lower>"
    VFSDirNode *dir;
    size_t index;
    struct VFSChildRef *next;
} VFSChildRef;

typedef struct {
    int active;
    char game_root[1024];
    char game_root_real[1024];
    char vanilla_data[1024];

    VFSFileEntry **file_buckets;
    size_t file_bucket_count;
    size_t file_count;

    VFSDirNode **dir_buckets;
    size_t dir_bucket_count;
    size_t dir_count;

    VFSChildRef **child_buckets;
    size_t child_bucket_count;
} ModVFSState;

static ModVFSState g_vfs;

static uint64_t fnv1a_lower(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = (unsigned char)tolower(*p);
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

static char *strdup_lower(const char *s) {
    size_t n = strlen(s);
    char *out = malloc(n + 1);
    if (!out) return NULL;
    for (size_t i = 0; i < n; i++) {
        out[i] = (char)tolower((unsigned char)s[i]);
    }
    out[n] = '\0';
    return out;
}

static void strip_trailing_slashes(char *p) {
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') {
        p[--n] = '\0';
    }
}

void mod_vfs_reset(void) {
    if (g_vfs.file_buckets) {
        for (size_t i = 0; i < g_vfs.file_bucket_count; i++) {
            VFSFileEntry *e = g_vfs.file_buckets[i];
            while (e) {
                VFSFileEntry *nxt = e->next;
                free(e->key_lower);
                free(e->real_path);
                free(e);
                e = nxt;
            }
        }
        free(g_vfs.file_buckets);
    }
    if (g_vfs.dir_buckets) {
        for (size_t i = 0; i < g_vfs.dir_bucket_count; i++) {
            VFSDirNode *d = g_vfs.dir_buckets[i];
            while (d) {
                VFSDirNode *nxt = d->next;
                free(d->key_lower);
                free(d->real_path);
                for (size_t j = 0; j < d->count; j++) {
                    free((void *)d->entries[j].name);
                    free((void *)d->entries[j].real_path);
                }
                free(d->entries);
                free(d);
                d = nxt;
            }
        }
        free(g_vfs.dir_buckets);
    }
    if (g_vfs.child_buckets) {
        for (size_t i = 0; i < g_vfs.child_bucket_count; i++) {
            VFSChildRef *c = g_vfs.child_buckets[i];
            while (c) {
                VFSChildRef *nxt = c->next;
                free(c->composite_lower);
                free(c);
                c = nxt;
            }
        }
        free(g_vfs.child_buckets);
    }
    memset(&g_vfs, 0, sizeof(g_vfs));
}

int mod_vfs_is_active(void) {
    return g_vfs.active;
}

static void file_map_rehash(size_t new_cap) {
    VFSFileEntry **nb = calloc(new_cap, sizeof(*nb));
    if (!nb) return;
    for (size_t i = 0; i < g_vfs.file_bucket_count; i++) {
        VFSFileEntry *e = g_vfs.file_buckets[i];
        while (e) {
            VFSFileEntry *nxt = e->next;
            size_t b = (size_t)(fnv1a_lower(e->key_lower) % new_cap);
            e->next = nb[b];
            nb[b] = e;
            e = nxt;
        }
    }
    free(g_vfs.file_buckets);
    g_vfs.file_buckets = nb;
    g_vfs.file_bucket_count = new_cap;
}

static VFSFileEntry *file_map_find(const char *rel_lower) {
    if (!g_vfs.file_bucket_count) return NULL;
    size_t b = (size_t)(fnv1a_lower(rel_lower) % g_vfs.file_bucket_count);
    for (VFSFileEntry *e = g_vfs.file_buckets[b]; e; e = e->next) {
        if (strcmp(e->key_lower, rel_lower) == 0) return e;
    }
    return NULL;
}

static void file_map_put(const char *rel_path, const char *real_path) {
    char *kl = strdup_lower(rel_path);
    if (!kl) return;
    VFSFileEntry *existing = file_map_find(kl);
    if (existing) {
        free(kl);
        char *copy = strdup(real_path);
        if (copy) {
            free(existing->real_path);
            existing->real_path = copy;
        }
        return;
    }
    if (g_vfs.file_count + 1 > (g_vfs.file_bucket_count * 3) / 4) {
        file_map_rehash(g_vfs.file_bucket_count ? g_vfs.file_bucket_count * 2 : 1024);
    }
    size_t b = (size_t)(fnv1a_lower(kl) % g_vfs.file_bucket_count);
    VFSFileEntry *e = calloc(1, sizeof(*e));
    if (!e) { free(kl); return; }
    e->key_lower = kl;
    e->real_path = strdup(real_path);
    if (!e->real_path) { free(kl); free(e); return; }
    e->next = g_vfs.file_buckets[b];
    g_vfs.file_buckets[b] = e;
    g_vfs.file_count++;
}

static void dir_map_rehash(size_t new_cap) {
    VFSDirNode **nb = calloc(new_cap, sizeof(*nb));
    if (!nb) return;
    for (size_t i = 0; i < g_vfs.dir_bucket_count; i++) {
        VFSDirNode *d = g_vfs.dir_buckets[i];
        while (d) {
            VFSDirNode *nxt = d->next;
            size_t b = (size_t)(fnv1a_lower(d->key_lower) % new_cap);
            d->next = nb[b];
            nb[b] = d;
            d = nxt;
        }
    }
    free(g_vfs.dir_buckets);
    g_vfs.dir_buckets = nb;
    g_vfs.dir_bucket_count = new_cap;
}

static VFSDirNode *dir_map_find(const char *dir_lower) {
    if (!g_vfs.dir_bucket_count) return NULL;
    size_t b = (size_t)(fnv1a_lower(dir_lower) % g_vfs.dir_bucket_count);
    for (VFSDirNode *d = g_vfs.dir_buckets[b]; d; d = d->next) {
        if (strcmp(d->key_lower, dir_lower) == 0) return d;
    }
    return NULL;
}

static VFSDirNode *dir_map_get_or_create(const char *rel_dir, const char *real_path) {
    char *kl = strdup_lower(rel_dir);
    if (!kl) return NULL;
    VFSDirNode *d = dir_map_find(kl);
    if (d) {
        free(kl);
        if (real_path && real_path[0]) {
            char *copy = strdup(real_path);
            if (copy) {
                free(d->real_path);
                d->real_path = copy;
            }
        }
        return d;
    }
    if (g_vfs.dir_count + 1 > (g_vfs.dir_bucket_count * 3) / 4) {
        dir_map_rehash(g_vfs.dir_bucket_count ? g_vfs.dir_bucket_count * 2 : 256);
    }
    size_t b = (size_t)(fnv1a_lower(kl) % g_vfs.dir_bucket_count);
    d = calloc(1, sizeof(*d));
    if (!d) { free(kl); return NULL; }
    d->key_lower = kl;
    d->real_path = strdup(real_path ? real_path : "");
    d->next = g_vfs.dir_buckets[b];
    g_vfs.dir_buckets[b] = d;
    g_vfs.dir_count++;
    return d;
}

static void child_map_rehash(size_t new_cap) {
    VFSChildRef **nb = calloc(new_cap, sizeof(*nb));
    if (!nb) return;
    for (size_t i = 0; i < g_vfs.child_bucket_count; i++) {
        VFSChildRef *c = g_vfs.child_buckets[i];
        while (c) {
            VFSChildRef *nxt = c->next;
            size_t b = (size_t)(fnv1a_lower(c->composite_lower) % new_cap);
            c->next = nb[b];
            nb[b] = c;
            c = nxt;
        }
    }
    free(g_vfs.child_buckets);
    g_vfs.child_buckets = nb;
    g_vfs.child_bucket_count = new_cap;
}

static size_t child_count_total = 0;

static VFSChildRef *child_map_find(const char *composite_lower) {
    if (!g_vfs.child_bucket_count) return NULL;
    size_t b = (size_t)(fnv1a_lower(composite_lower) % g_vfs.child_bucket_count);
    for (VFSChildRef *c = g_vfs.child_buckets[b]; c; c = c->next) {
        if (strcmp(c->composite_lower, composite_lower) == 0) return c;
    }
    return NULL;
}

static void dir_add_or_update_child(VFSDirNode *parent, const char *name, const char *real_path, int is_dir) {
    if (!parent || !name || !name[0]) return;
    size_t dl = strlen(parent->key_lower);
    size_t nl = strlen(name);
    char *comp = malloc(dl + 1 + nl + 1);
    if (!comp) return;
    memcpy(comp, parent->key_lower, dl);
    comp[dl] = '\x1f';
    for (size_t i = 0; i < nl; i++) comp[dl + 1 + i] = (char)tolower((unsigned char)name[i]);
    comp[dl + 1 + nl] = '\0';

    VFSChildRef *ref = child_map_find(comp);
    if (ref) {
        free(comp);
        ModVFSDirEntry *entry = &ref->dir->entries[ref->index];
        char *ncopy = strdup(name);
        char *rcopy = strdup(real_path);
        if (ncopy) { free((void *)entry->name); entry->name = ncopy; }
        if (rcopy) { free((void *)entry->real_path); entry->real_path = rcopy; }
        entry->is_dir = is_dir;
        return;
    }

    if (parent->count >= parent->cap) {
        size_t ncap = parent->cap ? parent->cap * 2 : 16;
        ModVFSDirEntry *na = realloc(parent->entries, ncap * sizeof(*na));
        if (!na) { free(comp); return; }
        parent->entries = na;
        parent->cap = ncap;
    }
    size_t idx = parent->count++;
    parent->entries[idx].name = strdup(name);
    parent->entries[idx].real_path = strdup(real_path);
    parent->entries[idx].is_dir = is_dir;
    parent->entries[idx].virtual_mtime = 0;

    if (child_count_total + 1 > (g_vfs.child_bucket_count * 3) / 4) {
        child_map_rehash(g_vfs.child_bucket_count ? g_vfs.child_bucket_count * 2 : 2048);
    }
    size_t b = (size_t)(fnv1a_lower(comp) % g_vfs.child_bucket_count);
    VFSChildRef *c = calloc(1, sizeof(*c));
    if (!c) { free(comp); return; }
    c->composite_lower = comp;
    c->dir = parent;
    c->index = idx;
    c->next = g_vfs.child_buckets[b];
    g_vfs.child_buckets[b] = c;
    child_count_total++;
}

static int should_skip_dirent(const char *name, int top_level_mod) {
    if (!name || !name[0]) return 1;
    if (name[0] == '.') {
        if (name[1] == '\0') return 1;
        if (name[1] == '.' && name[2] == '\0') return 1;
        if (name[1] == '_') return 1;
        if (strcasecmp(name, ".DS_Store") == 0) return 1;
    }
    if (top_level_mod && strcasecmp(name, "fomod") == 0) return 1;
    return 0;
}

static void scan_tree(const char *host_dir, const char *rel_dir, VFSDirNode *parent_node, int is_mod_top) {
    DIR *d = opendir(host_dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (should_skip_dirent(e->d_name, is_mod_top)) continue;
        char full[1400];
        snprintf(full, sizeof(full), "%s/%s", host_dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;

        char rel_child[1024];
        if (rel_dir[0]) snprintf(rel_child, sizeof(rel_child), "%s/%s", rel_dir, e->d_name);
        else snprintf(rel_child, sizeof(rel_child), "%s", e->d_name);

        if (S_ISDIR(st.st_mode)) {
            dir_add_or_update_child(parent_node, e->d_name, full, 1);
            VFSDirNode *sub = dir_map_get_or_create(rel_child, full);
            scan_tree(full, rel_child, sub, 0);
        } else if (S_ISREG(st.st_mode)) {
            file_map_put(rel_child, full);
            dir_add_or_update_child(parent_node, e->d_name, full, 0);
        }
    }
    closedir(d);
}

int mod_vfs_configure(const char *game_root, const char *const *mod_dirs, size_t mod_count) {
    mod_vfs_reset();
    child_count_total = 0;

    if (!game_root || !game_root[0]) return 0;
    snprintf(g_vfs.game_root, sizeof(g_vfs.game_root), "%s", game_root);
    strip_trailing_slashes(g_vfs.game_root);
    if (!realpath(g_vfs.game_root, g_vfs.game_root_real)) {
        snprintf(g_vfs.game_root_real, sizeof(g_vfs.game_root_real), "%s", g_vfs.game_root);
    }
    strip_trailing_slashes(g_vfs.game_root_real);

    if (mod_count == 0 || !mod_dirs) {
        return 1;
    }

    // Locate vanilla Data directory (case-insensitive check for "Data")
    snprintf(g_vfs.vanilla_data, sizeof(g_vfs.vanilla_data), "%s/Data", g_vfs.game_root);
    struct stat dst;
    if (stat(g_vfs.vanilla_data, &dst) != 0 || !S_ISDIR(dst.st_mode)) {
        DIR *rd = opendir(g_vfs.game_root);
        if (rd) {
            struct dirent *de;
            while ((de = readdir(rd))) {
                if (strcasecmp(de->d_name, "data") == 0) {
                    snprintf(g_vfs.vanilla_data, sizeof(g_vfs.vanilla_data), "%s/%s", g_vfs.game_root, de->d_name);
                    break;
                }
            }
            closedir(rd);
        }
    }

    g_vfs.file_bucket_count = 4096;
    g_vfs.file_buckets = calloc(g_vfs.file_bucket_count, sizeof(*g_vfs.file_buckets));
    g_vfs.dir_bucket_count = 512;
    g_vfs.dir_buckets = calloc(g_vfs.dir_bucket_count, sizeof(*g_vfs.dir_buckets));
    g_vfs.child_bucket_count = 4096;
    g_vfs.child_buckets = calloc(g_vfs.child_bucket_count, sizeof(*g_vfs.child_buckets));
    if (!g_vfs.file_buckets || !g_vfs.dir_buckets || !g_vfs.child_buckets) {
        mod_vfs_reset();
        return 0;
    }

    VFSDirNode *root_node = dir_map_get_or_create("", g_vfs.vanilla_data);
    scan_tree(g_vfs.vanilla_data, "", root_node, 0);

    for (size_t i = 0; i < mod_count; i++) {
        if (mod_dirs[i] && mod_dirs[i][0]) {
            scan_tree(mod_dirs[i], "", root_node, 1);
        }
    }

    g_vfs.active = 1;
    fprintf(stderr, "[vfs] active: %zu mod(s), %zu virtual files, %zu directories\n",
            mod_count, g_vfs.file_count, g_vfs.dir_count);
    return 1;
}

void mod_vfs_set_plugin_order(const char *const *plugin_names, size_t plugin_count) {
    if (!g_vfs.active || !plugin_names) return;
    const time_t base_mtime = 1700000000;
    for (size_t i = 0; i < plugin_count; i++) {
        const char *name = plugin_names[i];
        if (!name || !name[0]) continue;
        time_t mt = base_mtime + (time_t)(i * 60);
        char *kl = strdup_lower(name);
        if (!kl) continue;
        VFSFileEntry *fe = file_map_find(kl);
        if (fe) fe->virtual_mtime = mt;

        // Composite key in root dir "" is "\x1f<plugin_lower>"
        size_t nlen = strlen(kl);
        char *comp = malloc(nlen + 2);
        if (comp) {
            comp[0] = '\x1f';
            memcpy(comp + 1, kl, nlen + 1);
            VFSChildRef *cr = child_map_find(comp);
            if (cr && cr->index < cr->dir->count) {
                cr->dir->entries[cr->index].virtual_mtime = mt;
            }
            free(comp);
        }
        free(kl);
    }
}

static int match_root_prefix(const char *norm, const char *root, const char **after_root) {
    size_t rlen = strlen(root);
    if (!rlen || strncmp(norm, root, rlen) != 0) return 0;
    if (norm[rlen] != '/') return 0;
    *after_root = norm + rlen + 1;
    return 1;
}

int mod_vfs_extract_data_rel(const char *path, char *rel_out, size_t rel_cap) {
    if (!g_vfs.active || !path || !rel_out || rel_cap == 0) return 0;
    char norm[1024];
    size_t k = 0;
    for (const char *p = path; *p && k < sizeof(norm) - 1; p++) {
        char c = (*p == '\\') ? '/' : *p;
        if (c == '/' && k > 0 && norm[k - 1] == '/') continue;
        norm[k++] = c;
    }
    norm[k] = '\0';
    strip_trailing_slashes(norm);

    const char *scan = norm;
    if (strncmp(scan, "./", 2) == 0) scan += 2;

    const char *after_root = NULL;
    if (match_root_prefix(scan, g_vfs.game_root, &after_root)) {
        scan = after_root;
    } else if (match_root_prefix(scan, g_vfs.game_root_real, &after_root)) {
        scan = after_root;
    }

    if (strncasecmp(scan, "data", 4) != 0) return 0;
    if (scan[4] == '\0') {
        rel_out[0] = '\0';
        return 1;
    }
    if (scan[4] != '/') return 0;

    const char *rel = scan + 5;
    while (*rel == '/') rel++;
    snprintf(rel_out, rel_cap, "%s", rel);
    return 1;
}

int mod_vfs_resolve(const char *rel_path, char *out_path, size_t out_cap, time_t *out_virtual_mtime) {
    if (!g_vfs.active || !rel_path || !out_path || out_cap == 0) return 0;
    char *kl = strdup_lower(rel_path);
    if (!kl) return 0;
    strip_trailing_slashes(kl);
    if (strcmp(kl, "/") == 0) kl[0] = '\0';

    VFSFileEntry *fe = file_map_find(kl);
    if (fe) {
        snprintf(out_path, out_cap, "%s", fe->real_path);
        if (out_virtual_mtime) *out_virtual_mtime = fe->virtual_mtime;
        free(kl);
        return 1;
    }

    VFSDirNode *dn = dir_map_find(kl);
    if (dn && dn->real_path[0]) {
        snprintf(out_path, out_cap, "%s", dn->real_path);
        if (out_virtual_mtime) *out_virtual_mtime = 0;
        free(kl);
        return 1;
    }
    free(kl);
    return 0;
}

const ModVFSDirEntry *mod_vfs_dir_entries(const char *rel_dir, size_t *out_count) {
    if (out_count) *out_count = 0;
    if (!g_vfs.active || !rel_dir) return NULL;
    char *kl = strdup_lower(rel_dir);
    if (!kl) return NULL;
    strip_trailing_slashes(kl);
    if (strcmp(kl, "/") == 0) kl[0] = '\0';
    VFSDirNode *dn = dir_map_find(kl);
    free(kl);
    if (!dn) return NULL;
    if (out_count) *out_count = dn->count;
    return dn->entries;
}
