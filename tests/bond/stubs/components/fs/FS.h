#pragma once

// Named in-memory files and fault injection for the BondStorage host tests. The production
// BondStorage.cpp is compiled unchanged against this small FS interface.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#define LFS_ERR_OK   0
#define LFS_O_RDONLY 1
#define LFS_O_WRONLY 2
#define LFS_O_CREAT  4
#define LFS_O_TRUNC  8

struct lfs_file_t {
  std::string path;
  size_t pos = 0;
};

namespace Pinetime {
  namespace Controllers {
    class FS {
    public:
      std::map<std::string, std::vector<uint8_t>> files;

      int openCalls = 0;
      int readCalls = 0;
      int writeCalls = 0;
      int closeCalls = 0;
      int renameCalls = 0;
      int deleteCalls = 0;

      int failOpenCall = -1;
      int failReadCall = -1;
      int failWriteCall = -1;
      int failCloseCall = -1;
      int shortReadCall = -1;
      int shortWriteCall = -1;
      size_t shortReadSize = 0;
      size_t shortWriteSize = 0;
      bool failRename = false;

      int FileOpen(lfs_file_t* file, const char* path, int flags) {
        const int call = openCalls++;
        if (call == failOpenCall) {
          return -1;
        }
        file->path = path;
        file->pos = 0;
        const auto existing = files.find(path);
        if ((flags & LFS_O_RDONLY) && existing == files.end()) {
          return -2;
        }
        if (flags & (LFS_O_WRONLY | LFS_O_CREAT)) {
          auto& contents = files[path];
          if (flags & LFS_O_TRUNC) {
            contents.clear();
          }
        }
        return LFS_ERR_OK;
      }

      int FileRead(lfs_file_t* file, uint8_t* out, uint32_t size) {
        const int call = readCalls++;
        if (call == failReadCall) {
          return -1;
        }
        const auto found = files.find(file->path);
        if (found == files.end()) {
          return -2;
        }
        const auto& contents = found->second;
        const size_t available = contents.size() - std::min(contents.size(), file->pos);
        size_t count = std::min<size_t>(size, available);
        if (call == shortReadCall) {
          count = std::min(count, shortReadSize);
        }
        if (count != 0) {
          std::memcpy(out, contents.data() + file->pos, count);
        }
        file->pos += count;
        return static_cast<int>(count);
      }

      int FileWrite(lfs_file_t* file, const uint8_t* in, uint32_t size) {
        const int call = writeCalls++;
        if (call == failWriteCall) {
          return -1;
        }
        size_t count = size;
        if (call == shortWriteCall) {
          count = std::min(count, shortWriteSize);
        }
        auto& contents = files[file->path];
        if (contents.size() < file->pos + count) {
          contents.resize(file->pos + count);
        }
        if (count != 0) {
          std::memcpy(contents.data() + file->pos, in, count);
        }
        file->pos += count;
        return static_cast<int>(count);
      }

      int FileClose(lfs_file_t*) {
        const int call = closeCalls++;
        return call == failCloseCall ? -1 : LFS_ERR_OK;
      }

      int Rename(const char* oldPath, const char* newPath) {
        renameCalls++;
        if (failRename) {
          return -1;
        }
        const auto old = files.find(oldPath);
        if (old == files.end()) {
          return -2;
        }
        auto contents = std::move(old->second);
        files.erase(old);
        files[newPath] = std::move(contents);
        return LFS_ERR_OK;
      }

      int FileDelete(const char* path) {
        deleteCalls++;
        return files.erase(path) == 1 ? LFS_ERR_OK : -2;
      }

      bool HasFile(const char* path) const {
        return files.find(path) != files.end();
      }
    };
  }
}
