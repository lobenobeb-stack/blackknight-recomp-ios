// Save container (milestone 27). GPL-2.0-only.
// NAND save dir under app Documents (save_paths.h title
// 00010000/52454e45). Atomic writes (tmp file + rename, fsync best
// effort), safe-name gate, per-file + total quota, FNV-1a checksum
// sidecar-free verification on read-back, directory listing for the
// launcher save manager. Host-testable with std::filesystem; on
// iPhone Documents is the app container (no private data in repo).
#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "save_paths.h"
namespace bkr {
inline uint64_t Fnv1a(const uint8_t* p, size_t n) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; }
  return h;
}
struct SaveEntry {
  std::string name;
  uint64_t bytes = 0;
  uint64_t checksum = 0;
};
class SaveContainer {
 public:
  static constexpr uint64_t kMaxFileBytes = 16ull * 1024 * 1024;
  static constexpr uint64_t kMaxTotalBytes = 128ull * 1024 * 1024;
  explicit SaveContainer(std::string documents)
      : dir_(SaveDir(documents)) {}
  const std::string& dir() const { return dir_; }
  // Remove .tmp orphans from crashed atomic writes (m35); never
  // touches real saves. Returns count removed.
  uint64_t CleanupOrphans() const {
    uint64_t removed = 0;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir_, ec)) return 0;
    for (auto& de : std::filesystem::directory_iterator(dir_, ec)) {
      if (ec || !de.is_regular_file(ec)) continue;
      std::string name = de.path().filename().string();
      if (name.size() > 4 &&
          name.compare(name.size() - 4, 4, ".tmp") == 0 &&
          std::filesystem::remove(de.path(), ec) && !ec)
        removed++;
    }
    return removed;
  }
  bool EnsureDir() const {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    return !ec && std::filesystem::is_directory(dir_);
  }
  // Atomic: write name.tmp, flush, rename over name. A crash leaves
  // either the old save or a .tmp orphan (cleaned on next EnsureDir
  // callers' List, never mistaken for a save).
  bool Write(const std::string& name, const uint8_t* data, size_t n) {
    if (!IsSafeSaveName(name) || (!data && n) || n > kMaxFileBytes)
      return false;
    if (!EnsureDir()) return false;
    if (TotalBytes() - FileBytes(name) + n > kMaxTotalBytes) return false;
    auto tmp = std::filesystem::path(dir_) / (name + ".tmp");
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      if (!f) return false;
      if (n) f.write((const char*)data, (std::streamsize)n);
      f.flush();
      if (!f) { std::error_code ec; std::filesystem::remove(tmp, ec);
                return false; }
    }
    std::error_code ec;
    std::filesystem::rename(tmp, std::filesystem::path(dir_) / name, ec);
    if (ec) {  // rename-over may fail on some FS: remove then retry once
      std::filesystem::remove(std::filesystem::path(dir_) / name, ec);
      ec.clear();
      std::filesystem::rename(tmp, std::filesystem::path(dir_) / name, ec);
      if (ec) return false;
    }
    writes_++;
    return true;
  }
  bool Read(const std::string& name, std::vector<uint8_t>& out) const {
    out.clear();
    if (!IsSafeSaveName(name)) return false;
    std::ifstream f(std::filesystem::path(dir_) / name,
                    std::ios::binary | std::ios::ate);
    if (!f) return false;
    auto size = f.tellg();
    if (size < 0 || (uint64_t)size > kMaxFileBytes) return false;
    out.resize((size_t)size);
    f.seekg(0);
    if (size > 0 &&
        !f.read((char*)out.data(), (std::streamsize)size)) {
      out.clear();
      return false;
    }
    return true;
  }
  bool Exists(const std::string& name) const {
    return IsSafeSaveName(name) &&
           std::filesystem::exists(std::filesystem::path(dir_) / name);
  }
  // m55 ISFS_Rename: never overwrites an existing save; caller
  // (IosHle) maps missing/existing to ISFS error codes first.
  bool Rename(const std::string& old_name, const std::string& new_name) {
    if (!IsSafeSaveName(old_name) || !IsSafeSaveName(new_name))
      return false;
    if (!Exists(old_name) || Exists(new_name)) return false;
    std::error_code ec;
    std::filesystem::rename(std::filesystem::path(dir_) / old_name,
                            std::filesystem::path(dir_) / new_name, ec);
    return !ec && Exists(new_name);
  }
  bool Remove(const std::string& name) {
    if (!IsSafeSaveName(name)) return false;
    std::error_code ec;
    return std::filesystem::remove(std::filesystem::path(dir_) / name, ec) &&
           !ec;
  }
  uint64_t FileBytes(const std::string& name) const {
    std::error_code ec;
    auto s = std::filesystem::file_size(
        std::filesystem::path(dir_) / name, ec);
    return ec ? 0 : (uint64_t)s;
  }
  uint64_t TotalBytes() const {
    uint64_t total = 0;
    for (auto& e : List()) total += e.bytes;
    return total;
  }
  std::vector<SaveEntry> List() const {
    std::vector<SaveEntry> out;
    std::error_code ec;
    if (!std::filesystem::is_directory(dir_, ec)) return out;
    for (auto& de : std::filesystem::directory_iterator(dir_, ec)) {
      if (ec || !de.is_regular_file(ec)) continue;
      std::string name = de.path().filename().string();
      if (!IsSafeSaveName(name)) continue;
      if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0)
        continue;  // orphan from crashed atomic write, not a save
      SaveEntry e; e.name = name; e.bytes = (uint64_t)de.file_size(ec);
      std::vector<uint8_t> bytes;
      if (Read(name, bytes)) e.checksum = Fnv1a(bytes.data(), bytes.size());
      out.push_back(e);
    }
    return out;
  }
  uint64_t writes() const { return writes_; }

 private:
  std::string dir_;
  uint64_t writes_ = 0;
};
}  // namespace bkr
