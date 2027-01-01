#define _POSIX_C_SOURCE 200809L /* fseeko under -std=c11 */
#include "disc_fs.h"

#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

static int copy_bounded(char *dst, size_t cap, const char *src) {
    size_t len = strlen(src);
    if (len + 1 > cap) return 0;
    memcpy(dst, src, len + 1);
    return 1;
}

wn_disc_status wn_disc_fs_init(wn_disc_fs *fs, const char *root) {
    if (!fs || !root || !root[0]) return WN_DISC_BAD_ARGUMENT;
    memset(fs, 0, sizeof(*fs));
    if (!copy_bounded(fs->root, sizeof(fs->root), root))
        return WN_DISC_BAD_PATH;
    /* Strip trailing separators so joins are uniform. */
    size_t len = strlen(fs->root);
    while (len > 1 && (fs->root[len - 1] == '/' || fs->root[len - 1] == '\\'))
        fs->root[--len] = '\0';
    return WN_DISC_OK;
}

wn_disc_status wn_disc_fs_resolve(const wn_disc_fs *fs,
                                  const char *guest_path,
                                  char *out, size_t out_cap) {
    if (!fs || !guest_path || !out || out_cap == 0)
        return WN_DISC_BAD_ARGUMENT;
    const char *path = guest_path;
    while (*path == '/') path++;           /* guest paths are disc-rooted */
    if (!*path) return WN_DISC_BAD_PATH;
    if (strchr(path, '\\')) return WN_DISC_BAD_PATH;
    if (path[1] == ':') return WN_DISC_BAD_PATH;  /* host drive path */
    /* Reject any ".." or "." component. */
    const char *component = path;
    for (;;) {
        const char *slash = strchr(component, '/');
        size_t clen = slash ? (size_t)(slash - component) : strlen(component);
        if (clen == 0) return WN_DISC_BAD_PATH;   /* "//" inside path */
        if ((clen == 1 && component[0] == '.') ||
            (clen == 2 && component[0] == '.' && component[1] == '.'))
            return WN_DISC_BAD_PATH;
        if (!slash) break;
        component = slash + 1;
    }
    size_t root_len = strlen(fs->root);
    size_t path_len = strlen(path);
    if (root_len + 1 + path_len + 1 > out_cap) return WN_DISC_BAD_PATH;
    memcpy(out, fs->root, root_len);
    out[root_len] = '/';
    memcpy(out + root_len + 1, path, path_len + 1);
    return WN_DISC_OK;
}

/* Wii DVD path lookup is case-insensitive (guest library compares
 * with tolower), but the extracted tree keeps disc case and iOS/
 * Linux host filesystems may not fold case. Exact fopen first;
 * on miss, walk components matching directory entries
 * case-insensitively (ASCII) so /SOUND/TEST.BIN finds
 * sound/test.bin. KartPad/WiiCompiled likewise build a
 * case-insensitive FST index over the extracted DATA tree. */
static int ascii_ieq(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 'a' + 'A');
        if (ca != cb) return 0;
    }
    return *a == *b;
}
#if !defined(_WIN32)
static int resolve_case_insensitive(const wn_disc_fs *fs,
                                    const char *guest_path,
                                    char *out, size_t out_cap) {
    const char *path = guest_path;
    while (*path == '/') path++;
    if (!*path || strlen(fs->root) + 1 >= out_cap) return 0;
    memcpy(out, fs->root, strlen(fs->root) + 1);
    const char *component = path;
    for (;;) {
        const char *slash = strchr(component, '/');
        size_t clen = slash ? (size_t)(slash - component)
                            : strlen(component);
        if (clen == 0 || clen >= WN_DISC_FS_MAX_PATH) return 0;
        char want[WN_DISC_FS_MAX_PATH];
        memcpy(want, component, clen); want[clen] = '\0';
        DIR *handle = opendir(out);
        if (!handle) return 0;
        struct dirent *entry; char found[WN_DISC_FS_MAX_PATH] = "";
        while ((entry = readdir(handle)) != NULL) {
            if (ascii_ieq(entry->d_name, want)) {
                if (strlen(entry->d_name) < sizeof found)
                    memcpy(found, entry->d_name,
                           strlen(entry->d_name) + 1);
                break;
            }
        }
        closedir(handle);
        if (!found[0]) return 0;
        size_t olen = strlen(out), flen = strlen(found);
        if (olen + 1 + flen + 1 > out_cap) return 0;
        out[olen] = '/';
        memcpy(out + olen + 1, found, flen + 1);
        if (!slash) return 1;
        component = slash + 1;
    }
}
#endif

static wn_disc_handle *get_handle(wn_disc_fs *fs, int handle) {
    if (!fs || handle < 0 || handle >= WN_DISC_FS_MAX_HANDLES) return NULL;
    wn_disc_handle *entry = &fs->handles[handle];
    return entry->in_use ? entry : NULL;
}

wn_disc_status wn_disc_fs_open(wn_disc_fs *fs, const char *guest_path,
                               int *handle_out) {
    if (!fs || !handle_out) return WN_DISC_BAD_ARGUMENT;
    char host[WN_DISC_FS_MAX_PATH];
    wn_disc_status status = wn_disc_fs_resolve(fs, guest_path, host, sizeof(host));
    if (status != WN_DISC_OK) return status;
    int slot = -1;
    for (int i = 0; i < WN_DISC_FS_MAX_HANDLES; i++)
        if (!fs->handles[i].in_use) { slot = i; break; }
    if (slot < 0) return WN_DISC_NO_HANDLES;
    FILE *file = fopen(host, "rb");
#if !defined(_WIN32)
    if (!file && resolve_case_insensitive(fs, guest_path, host,
                                          sizeof(host)))
        file = fopen(host, "rb");
#endif
    if (!file) return WN_DISC_NOT_FOUND;
    if (fseek(file, 0, SEEK_END) != 0) { fclose(file); return WN_DISC_IO_ERROR; }
    long size = ftell(file);
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return WN_DISC_IO_ERROR;
    }
    fs->handles[slot].file = file;
    fs->handles[slot].size = (uint64_t)size;
    fs->handles[slot].in_use = 1;
    *handle_out = slot;
    return WN_DISC_OK;
}

wn_disc_status wn_disc_fs_size(wn_disc_fs *fs, int handle, uint64_t *size_out) {
    wn_disc_handle *entry = get_handle(fs, handle);
    if (!entry || !size_out) return WN_DISC_BAD_HANDLE;
    *size_out = entry->size;
    return WN_DISC_OK;
}

wn_disc_status wn_disc_fs_read(wn_disc_fs *fs, int handle, void *dst,
                               size_t len, size_t *read_out) {
    wn_disc_handle *entry = get_handle(fs, handle);
    if (!entry) return WN_DISC_BAD_HANDLE;
    if (!dst && len) return WN_DISC_BAD_ARGUMENT;
    size_t got = len ? fread(dst, 1, len, entry->file) : 0;
    if (got < len && ferror(entry->file)) return WN_DISC_IO_ERROR;
    if (read_out) *read_out = got;
    return WN_DISC_OK;
}

wn_disc_status wn_disc_fs_seek(wn_disc_fs *fs, int handle, uint64_t offset) {
    wn_disc_handle *entry = get_handle(fs, handle);
    if (!entry) return WN_DISC_BAD_HANDLE;
    if (offset > entry->size) offset = entry->size;
    if (fseek(entry->file, (long)offset, SEEK_SET) != 0)
        return WN_DISC_IO_ERROR;
    return WN_DISC_OK;
}

wn_disc_status wn_disc_fs_close(wn_disc_fs *fs, int handle) {
    wn_disc_handle *entry = get_handle(fs, handle);
    if (!entry) return WN_DISC_BAD_HANDLE;
    fclose(entry->file);
    entry->file = NULL;
    entry->size = 0;
    entry->in_use = 0;
    return WN_DISC_OK;
}

wn_disc_status wn_disc_fs_tell(wn_disc_fs *fs, int handle,
                               uint64_t *pos_out) {
    wn_disc_handle *entry = get_handle(fs, handle);
    if (!entry || !pos_out) return WN_DISC_BAD_HANDLE;
    long pos = ftell(entry->file);
    if (pos < 0) return WN_DISC_IO_ERROR;
    *pos_out = (uint64_t)pos;
    return WN_DISC_OK;
}

void wn_disc_fs_close_all(wn_disc_fs *fs) {
    if (!fs) return;
    for (int i = 0; i < WN_DISC_FS_MAX_HANDLES; i++)
        if (fs->handles[i].in_use) wn_disc_fs_close(fs, i);
}

#if defined(_WIN32)
static long count_recursive(const char *dir, int depth) {
    if (depth > 32) return 0;
    char pattern[WN_DISC_FS_MAX_PATH];
    size_t len = strlen(dir);
    if (len + 3 > sizeof(pattern)) return 0;
    memcpy(pattern, dir, len);
    memcpy(pattern + len, "/*", 3);
    WIN32_FIND_DATAA data;
    HANDLE find = FindFirstFileA(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return depth == 0 ? -1 : 0;
    long total = 0;
    do {
        if (strcmp(data.cFileName, ".") == 0 ||
            strcmp(data.cFileName, "..") == 0)
            continue;
        char child[WN_DISC_FS_MAX_PATH];
        size_t name_len = strlen(data.cFileName);
        if (len + 1 + name_len + 1 > sizeof(child)) continue;
        memcpy(child, dir, len);
        child[len] = '/';
        memcpy(child + len + 1, data.cFileName, name_len + 1);
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            total += count_recursive(child, depth + 1);
        else
            total += 1;
    } while (FindNextFileA(find, &data));
    FindClose(find);
    return total;
}
#else
static long count_recursive(const char *dir, int depth) {
    if (depth > 32) return 0;
    DIR *handle = opendir(dir);
    if (!handle) return depth == 0 ? -1 : 0;
    long total = 0;
    struct dirent *entry;
    while ((entry = readdir(handle)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0)
            continue;
        char child[WN_DISC_FS_MAX_PATH];
        size_t len = strlen(dir), name_len = strlen(entry->d_name);
        if (len + 1 + name_len + 1 > sizeof(child)) continue;
        memcpy(child, dir, len);
        child[len] = '/';
        memcpy(child + len + 1, entry->d_name, name_len + 1);
        struct stat st;
        if (stat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode))
            total += count_recursive(child, depth + 1);
        else if (S_ISREG(st.st_mode))
            total += 1;
    }
    closedir(handle);
    return total;
}
#endif

long wn_disc_fs_count_files(const char *root) {
    if (!root || !root[0]) return -1;
    return count_recursive(root, 0);
}

const char *wn_disc_status_name(wn_disc_status status) {
    switch (status) {
        case WN_DISC_OK: return "ok";
        case WN_DISC_NOT_FOUND: return "not-found";
        case WN_DISC_BAD_PATH: return "bad-path";
        case WN_DISC_NO_HANDLES: return "no-handles";
        case WN_DISC_BAD_HANDLE: return "bad-handle";
        case WN_DISC_IO_ERROR: return "io-error";
        case WN_DISC_BAD_ARGUMENT: return "bad-argument";
    }
    return "unknown";
}

/* ---- Synthesized FST + virtual partition extents (disc_fs.h) ---- */

static char *dup_str(const char *src) {
    size_t len = strlen(src) + 1;
    char *copy = malloc(len);
    if (copy) memcpy(copy, src, len);
    return copy;
}

typedef struct {
    char *name;
    int is_dir;
    uint64_t size;
} fst_child;

static int fst_child_cmp(const void *a, const void *b) {
    /* Disc mastering sorts FST children case-insensitively,
     * comparing as uppercase (Dolphin VolumeDirectory); plain
     * strcmp puts '_' and lowercase in the wrong order vs the
     * real disc. Tie-break exact for determinism. */
    const char *x = ((const fst_child *)a)->name;
    const char *y = ((const fst_child *)b)->name;
    for (;;) {
        char cx = *x, cy = *y;
        if (cx >= 'a' && cx <= 'z') cx = (char)(cx - 'a' + 'A');
        if (cy >= 'a' && cy <= 'z') cy = (char)(cy - 'a' + 'A');
        if (cx != cy) return (unsigned char)cx < (unsigned char)cy
                                 ? -1 : 1;
        if (!cx) break;
        x++; y++;
    }
    return strcmp(((const fst_child *)a)->name,
                  ((const fst_child *)b)->name);
}

static void fst_children_free(fst_child *children, size_t count) {
    for (size_t i = 0; i < count; i++) free(children[i].name);
    free(children);
}

static wn_disc_status fst_children_push(fst_child **children, size_t *count,
                                        size_t *cap, const char *name,
                                        int is_dir, uint64_t size) {
    if (*count == *cap) {
        size_t next = *cap ? *cap * 2 : 16;
        fst_child *grown = realloc(*children, next * sizeof *grown);
        if (!grown) return WN_DISC_IO_ERROR;
        *children = grown;
        *cap = next;
    }
    char *copy = dup_str(name);
    if (!copy) return WN_DISC_IO_ERROR;
    (*children)[*count].name = copy;
    (*children)[*count].is_dir = is_dir;
    (*children)[*count].size = size;
    (*count)++;
    return WN_DISC_OK;
}

/* List one host directory's children (unsorted; caller sorts).
 * Non-regular, non-directory entries are skipped: they cannot be
 * disc files. */
static wn_disc_status fst_list_dir(const char *host_dir,
                                   fst_child **children_out,
                                   size_t *count_out) {
    fst_child *children = NULL;
    size_t count = 0, cap = 0;
    wn_disc_status status = WN_DISC_OK;
#if defined(_WIN32)
    char pattern[WN_DISC_FS_MAX_PATH];
    size_t len = strlen(host_dir);
    if (len + 3 > sizeof pattern) return WN_DISC_BAD_PATH;
    memcpy(pattern, host_dir, len);
    memcpy(pattern + len, "/*", 3);
    WIN32_FIND_DATAA data;
    HANDLE find = FindFirstFileA(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return WN_DISC_NOT_FOUND;
    do {
        if (strcmp(data.cFileName, ".") == 0 ||
            strcmp(data.cFileName, "..") == 0)
            continue;
        int is_dir =
            (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        uint64_t size = ((uint64_t)data.nFileSizeHigh << 32) |
                        data.nFileSizeLow;
        status = fst_children_push(&children, &count, &cap,
                                   data.cFileName, is_dir,
                                   is_dir ? 0 : size);
    } while (status == WN_DISC_OK && FindNextFileA(find, &data));
    FindClose(find);
#else
    DIR *handle = opendir(host_dir);
    if (!handle) return WN_DISC_NOT_FOUND;
    struct dirent *entry;
    while (status == WN_DISC_OK && (entry = readdir(handle)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0)
            continue;
        char child[WN_DISC_FS_MAX_PATH];
        size_t dir_len = strlen(host_dir), name_len = strlen(entry->d_name);
        if (dir_len + 1 + name_len + 1 > sizeof child) {
            status = WN_DISC_BAD_PATH;
            break;
        }
        memcpy(child, host_dir, dir_len);
        child[dir_len] = '/';
        memcpy(child + dir_len + 1, entry->d_name, name_len + 1);
        struct stat st;
        if (stat(child, &st) != 0) continue; /* dangling: not a disc file */
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) continue;
        status = fst_children_push(&children, &count, &cap, entry->d_name,
                                   S_ISDIR(st.st_mode),
                                   S_ISDIR(st.st_mode)
                                       ? 0
                                       : (uint64_t)st.st_size);
    }
    closedir(handle);
#endif
    if (status != WN_DISC_OK) {
        fst_children_free(children, count);
        return status;
    }
    *children_out = children;
    *count_out = count;
    return WN_DISC_OK;
}

typedef struct {
    char *name;     /* entry name, "" for root */
    char *rel_path; /* guest-relative path, "" for root */
    int is_dir;
    uint64_t size;  /* file size; dirs use next */
    uint32_t parent;
    uint32_t next;  /* dir subtree-end index */
    uint64_t offset;/* file virtual offset */
} fst_node;

typedef struct {
    fst_node *nodes;
    size_t count, cap;
} fst_builder;

static void fst_builder_free(fst_builder *builder) {
    for (size_t i = 0; i < builder->count; i++) {
        free(builder->nodes[i].name);
        free(builder->nodes[i].rel_path);
    }
    free(builder->nodes);
    memset(builder, 0, sizeof *builder);
}

/* Pre-order DFS: append this entry, then (for dirs) sorted
 * children recursively; next = index just past the subtree.
 * Entry order is therefore the FST order the guest's linear
 * per-directory scan expects, on both host platforms. */
static wn_disc_status fst_walk(fst_builder *builder, const char *host_dir,
                               const char *rel_dir, const char *name,
                               int is_dir, uint64_t size,
                               uint32_t parent, int depth) {
    if (depth > 32 || builder->count >= 1000000u)
        return WN_DISC_IO_ERROR;
    if (builder->count == builder->cap) {
        size_t next_cap = builder->cap ? builder->cap * 2 : 64;
        fst_node *grown = realloc(builder->nodes,
                                  next_cap * sizeof *grown);
        if (!grown) return WN_DISC_IO_ERROR;
        builder->nodes = grown;
        builder->cap = next_cap;
    }
    uint32_t index = (uint32_t)builder->count;
    fst_node *node = &builder->nodes[builder->count++];
    memset(node, 0, sizeof *node);
    node->name = dup_str(name);
    node->rel_path = dup_str(rel_dir);
    if (!node->name || !node->rel_path) return WN_DISC_IO_ERROR;
    node->is_dir = is_dir;
    node->size = size;
    node->parent = parent;
    if (!is_dir) return WN_DISC_OK;

    fst_child *children = NULL;
    size_t child_count = 0;
    wn_disc_status status = fst_list_dir(host_dir, &children, &child_count);
    if (status != WN_DISC_OK) return status;
    qsort(children, child_count, sizeof *children, fst_child_cmp);
    for (size_t i = 0; i < child_count && status == WN_DISC_OK; i++) {
        char child_host[WN_DISC_FS_MAX_PATH];
        char child_rel[WN_DISC_FS_MAX_PATH];
        size_t host_len = strlen(host_dir), rel_len = strlen(rel_dir);
        size_t name_len = strlen(children[i].name);
        if (host_len + 1 + name_len + 1 > sizeof child_host ||
            (rel_len && rel_len + 1 + name_len + 1 > sizeof child_rel) ||
            (!rel_len && name_len + 1 > sizeof child_rel)) {
            status = WN_DISC_BAD_PATH;
            break;
        }
        memcpy(child_host, host_dir, host_len);
        child_host[host_len] = '/';
        memcpy(child_host + host_len + 1, children[i].name, name_len + 1);
        if (rel_len) {
            memcpy(child_rel, rel_dir, rel_len);
            child_rel[rel_len] = '/';
            memcpy(child_rel + rel_len + 1, children[i].name,
                   name_len + 1);
        } else {
            memcpy(child_rel, children[i].name, name_len + 1);
        }
        status = fst_walk(builder, child_host, child_rel,
                          children[i].name, children[i].is_dir,
                          children[i].size, index, depth + 1);
    }
    fst_children_free(children, child_count);
    if (status == WN_DISC_OK)
        builder->nodes[index].next = (uint32_t)builder->count;
    return status;
}

static void fst_put32(uint8_t *dst, uint32_t value) {
    dst[0] = value >> 24;
    dst[1] = value >> 16;
    dst[2] = value >> 8;
    dst[3] = value;
}

wn_disc_status wn_disc_fs_build_fst(wn_disc_fs *fs) {
    if (!fs || !fs->root[0]) return WN_DISC_BAD_ARGUMENT;
    fst_builder builder;
    memset(&builder, 0, sizeof builder);
    wn_disc_status status =
        fst_walk(&builder, fs->root, "", "", 1, 0, 0, 0);
    uint8_t *blob = NULL;
    wn_disc_extent *extents = NULL;
    size_t extent_count = 0;
    uint64_t disc_end = 0;
    size_t blob_size = 0;
    if (status == WN_DISC_OK) {
        /* Virtual offsets + string-table size, with the FST field
         * limits checked (24-bit name offset, 32-bit size and
         * offset>>2). */
        uint64_t cursor = WN_DISC_FST_FIRST_OFFSET;
        size_t strings = 1; /* root's empty name */
        for (size_t i = 0; i < builder.count && status == WN_DISC_OK; i++) {
            fst_node *node = &builder.nodes[i];
            if (i > 0) strings += strlen(node->name) + 1;
            if (node->is_dir) continue;
            if (node->size > 0xFFFFFFFFull) {
                status = WN_DISC_IO_ERROR;
                break;
            }
            cursor = (cursor + 31u) & ~31ull;
            if ((cursor >> 2) > 0xFFFFFFFFull ||
                cursor + node->size < cursor) {
                status = WN_DISC_IO_ERROR;
                break;
            }
            node->offset = cursor;
            cursor += node->size;
            extent_count++;
        }
        if (status == WN_DISC_OK && strings >= 0x1000000u)
            status = WN_DISC_IO_ERROR;
        if (status == WN_DISC_OK) {
            /* 32-padded: FST size fields are stored >>2. */
            blob_size = (builder.count * 12 + strings + 31u) & ~31u;
            blob = calloc(1, blob_size);
            extents = calloc(extent_count ? extent_count : 1,
                             sizeof *extents);
            if (!blob || !extents) status = WN_DISC_IO_ERROR;
        }
        if (status == WN_DISC_OK) {
            size_t name_off = 1;
            size_t extent_index = 0;
            for (size_t i = 0; i < builder.count; i++) {
                fst_node *node = &builder.nodes[i];
                uint8_t *entry = blob + i * 12;
                uint32_t this_name_off = 0;
                if (i > 0) {
                    this_name_off = (uint32_t)name_off;
                    size_t name_len = strlen(node->name) + 1;
                    memcpy(blob + builder.count * 12 + name_off,
                           node->name, name_len);
                    name_off += name_len;
                }
                fst_put32(entry, ((uint32_t)(node->is_dir ? 1 : 0) << 24) |
                                     this_name_off);
                if (node->is_dir) {
                    fst_put32(entry + 4, node->parent);
                    fst_put32(entry + 8, node->next);
                } else {
                    /* Wii FST stores file offsets >>2; the guest
                     * DVD library shifts back and DVDLowRead
                     * re-shifts, landing on node->offset. */
                    fst_put32(entry + 4, (uint32_t)(node->offset >> 2));
                    fst_put32(entry + 8, (uint32_t)node->size);
                    extents[extent_index].path = dup_str(node->rel_path);
                    if (!extents[extent_index].path) {
                        status = WN_DISC_IO_ERROR;
                        break;
                    }
                    extents[extent_index].offset = node->offset;
                    extents[extent_index].size = node->size;
                    extent_index++;
                }
            }
            disc_end = cursor;
            uint64_t blob_end = (uint64_t)WN_DISC_FST_BLOB_OFFSET +
                                blob_size;
            if (blob_end > disc_end) disc_end = blob_end;
        }
    }
    fst_builder_free(&builder);
    if (status != WN_DISC_OK) {
        free(blob);
        if (extents) {
            for (size_t i = 0; i < extent_count; i++)
                free(extents[i].path);
            free(extents);
        }
        return status; /* previous build (if any) stays installed */
    }
    /* Install, replacing any previous build. Entry count is
     * recovered from the root entry's size field. */
    for (size_t i = 0; i < fs->extent_count; i++)
        free(fs->extents[i].path);
    free(fs->extents);
    free(fs->fst);
    fs->fst = blob;
    fs->fst_size = blob_size;
    fs->fst_entries = ((uint32_t)blob[8] << 24) |
                      ((uint32_t)blob[9] << 16) |
                      ((uint32_t)blob[10] << 8) | blob[11];
    fs->extents = extents;
    fs->extent_count = extent_count;
    fs->disc_end = disc_end;
    return WN_DISC_OK;
}

const uint8_t *wn_disc_fs_fst(const wn_disc_fs *fs, size_t *size_out,
                              uint32_t *entries_out) {
    if (size_out) *size_out = fs ? fs->fst_size : 0;
    if (entries_out) *entries_out = fs ? fs->fst_entries : 0;
    return fs ? fs->fst : NULL;
}

/* Copy the overlap of [src_off, src_off+src_len) with the read
 * range [offset, offset+len) into dst. */
static void fst_copy_overlap(uint8_t *dst, uint64_t offset, size_t len,
                             const uint8_t *src, uint64_t src_off,
                             size_t src_len) {
    uint64_t begin = offset > src_off ? offset : src_off;
    uint64_t end = offset + len < src_off + src_len
                       ? offset + len
                       : src_off + src_len;
    if (begin < end)
        memcpy(dst + (begin - offset), src + (begin - src_off),
               (size_t)(end - begin));
}

wn_disc_status wn_disc_fs_read_at_offset(wn_disc_fs *fs, uint64_t offset,
                                         void *dst, size_t len) {
    if (!fs || (!dst && len) || len > (size_t)1 << 31)
        return WN_DISC_BAD_ARGUMENT;
    if (!fs->fst) return WN_DISC_NOT_FOUND;
    if (!len) return WN_DISC_OK;
    if (offset >= fs->disc_end) return WN_DISC_NOT_FOUND;
    memset(dst, 0, len); /* gaps / tail past disc_end: zeros */
    /* Partition-header words (builder/partition.py layout): DOL
     * offset 0 (no DOL extent; loaded directly), FST offset/size/
     * max-size >>2 describing the synthesized blob. */
    uint8_t header[16];
    memset(header, 0, sizeof header);
    fst_put32(header + 4, WN_DISC_FST_BLOB_OFFSET >> 2);
    fst_put32(header + 8, (uint32_t)(fs->fst_size >> 2));
    fst_put32(header + 12,
              (uint32_t)(((fs->fst_size + 31u) & ~31u) >> 2));
    fst_copy_overlap(dst, offset, len, header, 0x420, sizeof header);
    fst_copy_overlap(dst, offset, len, fs->fst,
                     WN_DISC_FST_BLOB_OFFSET, fs->fst_size);
    /* Extents are offset-ordered; binary-search the first that
     * could overlap, then walk the overlapping run. */
    size_t lo = 0, hi = fs->extent_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (fs->extents[mid].offset + fs->extents[mid].size <= offset)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (size_t i = lo; i < fs->extent_count; i++) {
        wn_disc_extent *extent = &fs->extents[i];
        if (extent->offset >= offset + len) break;
        uint64_t begin = offset > extent->offset ? offset : extent->offset;
        uint64_t end = offset + len < extent->offset + extent->size
                           ? offset + len
                           : extent->offset + extent->size;
        if (begin >= end) continue;
        char host[WN_DISC_FS_MAX_PATH];
        if (wn_disc_fs_resolve(fs, extent->path, host, sizeof host) !=
            WN_DISC_OK)
            return WN_DISC_IO_ERROR;
        FILE *file = fopen(host, "rb");
        if (!file) return WN_DISC_IO_ERROR;
#if defined(_WIN32)
        int seek_ok = _fseeki64(file, (long long)(begin - extent->offset),
                                SEEK_SET) == 0;
#else
        int seek_ok = fseeko(file, (off_t)(begin - extent->offset),
                             SEEK_SET) == 0;
#endif
        size_t want = (size_t)(end - begin);
        size_t got = seek_ok ? fread((uint8_t *)dst + (begin - offset), 1,
                                     want, file)
                             : 0;
        fclose(file);
        if (got != want) return WN_DISC_IO_ERROR;
    }
    return WN_DISC_OK;
}

void wn_disc_fs_free(wn_disc_fs *fs) {
    if (!fs) return;
    wn_disc_fs_close_all(fs);
    for (size_t i = 0; i < fs->extent_count; i++)
        free(fs->extents[i].path);
    free(fs->extents);
    free(fs->fst);
    memset(fs, 0, sizeof *fs);
}
