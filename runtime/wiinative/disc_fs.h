/* WiiNative disc filesystem: guest paths over embedded GameData/files.
 *
 * The extracted game partition's files/ tree is embedded in the IPA at
 * GameData/files/. This module resolves guest disc paths (as the game
 * would request them through the Wii disc/IOS layer) to host files
 * under that directory, with traversal protection, bounded handles,
 * and open/read/seek/size/close. It is the host-side backing store
 * for the IOS IPC layer (/dev/di, /dev/fs ioctls).
 *
 * It also synthesizes the partition FST the guest DVD library
 * expects in RAM (wn_disc_fs_build_fst): a recursive, name-sorted
 * walk of files/ becomes 12-byte big-endian FST entries (type byte
 * + 24-bit name offset, file offset stored >>2 as on Wii discs,
 * size; directories carry parent index / subtree-end index) plus a
 * string table, and a retained extent map assigning each file a
 * virtual partition offset (32-byte aligned, sequential from
 * WN_DISC_FST_FIRST_OFFSET). DVDLowRead (ios_ipc 0x71) serves
 * those extents via wn_disc_fs_read_at_offset, so the offsets the
 * guest computes from the FST (entry offset <<2) land on the real
 * embedded bytes. This is a virtual partition layout, not the
 * original disc's: file order/offsets differ from mastering, gaps
 * read as zeros, and there is no apploader/DOL/bi2 extent (the DOL
 * is loaded directly; partition-header words at 0x420..0x42C report
 * DOL offset 0 and the synthesized FST offset/size, >>2).
 */
#ifndef WIINATIVE_DISC_FS_H
#define WIINATIVE_DISC_FS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WN_DISC_FS_MAX_HANDLES 16
#define WN_DISC_FS_MAX_PATH 512

typedef enum {
    WN_DISC_OK = 0,
    WN_DISC_NOT_FOUND,
    WN_DISC_BAD_PATH,      /* traversal, absolute host path, too long */
    WN_DISC_NO_HANDLES,
    WN_DISC_BAD_HANDLE,
    WN_DISC_IO_ERROR,
    WN_DISC_BAD_ARGUMENT
} wn_disc_status;

typedef struct {
    FILE *file;
    uint64_t size;
    int in_use;
} wn_disc_handle;

/* One file's virtual partition extent (see header note). path is
 * the guest-relative path with '/' separators, owned by wn_disc_fs. */
typedef struct {
    char *path;
    uint64_t offset; /* virtual partition byte offset, 32-aligned */
    uint64_t size;
} wn_disc_extent;

/* First virtual file offset: above the partition header/apploader
 * area (0x0..0x50000) a real partition reserves. The synthesized
 * FST blob itself is readable at WN_DISC_FST_BLOB_OFFSET. */
#define WN_DISC_FST_FIRST_OFFSET 0x50000u
#define WN_DISC_FST_BLOB_OFFSET 0x40000u

typedef struct {
    char root[WN_DISC_FS_MAX_PATH]; /* host dir: .../GameData/files */
    wn_disc_handle handles[WN_DISC_FS_MAX_HANDLES];
    /* Synthesized FST (wn_disc_fs_build_fst); NULL/0 until built. */
    uint8_t *fst;
    size_t fst_size;
    uint32_t fst_entries; /* incl. root; root size field */
    wn_disc_extent *extents;
    size_t extent_count;
    uint64_t disc_end; /* end of last extent / FST blob */
} wn_disc_fs;

/* root is the host directory containing the extracted files/ tree. */
wn_disc_status wn_disc_fs_init(wn_disc_fs *fs, const char *root);

/* Resolve a guest path (e.g. "/sound/bgm.brstm" or "sound/bgm.brstm")
 * to a host path under root. Rejects "..", backslash traversal,
 * drive/absolute host paths and overlong paths. out must hold
 * WN_DISC_FS_MAX_PATH bytes. */
wn_disc_status wn_disc_fs_resolve(const wn_disc_fs *fs,
                                  const char *guest_path,
                                  char *out, size_t out_cap);

/* Open guest_path read-only. On success *handle_out is 0..MAX-1. */
wn_disc_status wn_disc_fs_open(wn_disc_fs *fs, const char *guest_path,
                               int *handle_out);
wn_disc_status wn_disc_fs_size(wn_disc_fs *fs, int handle, uint64_t *size_out);
/* Read up to len bytes at the handle's current position. */
wn_disc_status wn_disc_fs_read(wn_disc_fs *fs, int handle, void *dst,
                               size_t len, size_t *read_out);
/* Seek to absolute offset (clamped to file size). */
wn_disc_status wn_disc_fs_seek(wn_disc_fs *fs, int handle, uint64_t offset);
wn_disc_status wn_disc_fs_close(wn_disc_fs *fs, int handle);
/* Current read position of a handle. */
wn_disc_status wn_disc_fs_tell(wn_disc_fs *fs, int handle,
                               uint64_t *pos_out);
void wn_disc_fs_close_all(wn_disc_fs *fs);

/* Build (or rebuild) the synthesized FST + extent map from the
 * current files/ tree. Replaces any previous build. Fails
 * NOT_FOUND if root cannot be opened, BAD_PATH on overlong host
 * paths, IO_ERROR on allocation/size overflow (>16 MiB of names,
 * file >= 4 GiB, virtual disc past the >>2 offset range). */
wn_disc_status wn_disc_fs_build_fst(wn_disc_fs *fs);
/* Borrowed FST blob (NULL until built); size/entries may be NULL. */
const uint8_t *wn_disc_fs_fst(const wn_disc_fs *fs, size_t *size_out,
                              uint32_t *entries_out);
/* Read len bytes at a virtual partition offset (DVDLowRead
 * backing): file extents, the FST blob and the partition-header
 * FST words are served; gaps and the tail past disc_end within a
 * read that starts inside the virtual disc are zero-padded.
 * NOT_FOUND when no FST is built or offset >= disc_end (a read
 * entirely past the virtual disc is a drive error, not zeros). */
wn_disc_status wn_disc_fs_read_at_offset(wn_disc_fs *fs, uint64_t offset,
                                         void *dst, size_t len);
/* Close handles and free the FST/extents; root is cleared.
 * wn_disc_fs_init only resets a fresh/zeroed struct (it cannot
 * free, callers pass uninitialized storage): call this before
 * re-initializing a built fs. */
void wn_disc_fs_free(wn_disc_fs *fs);

/* Count regular files visible under root (recursive, bounded).
 * Returns -1 if root cannot be opened. Used by the boot report. */
long wn_disc_fs_count_files(const char *root);

const char *wn_disc_status_name(wn_disc_status status);

#ifdef __cplusplus
}
#endif
#endif
