#pragma once

#include <cstddef>
#include <cstdint>

#include "components/fs/FS.h"

namespace Pinetime {
  namespace Utility {
    /// Replace a file only after a complete temporary image has reached flash.
    ///
    /// littlefs rename is atomic, so a failed open, short write, close or rename leaves the previous
    /// live file available. The caller retains its dirty state and can retry while flash is awake.
    inline bool WriteFileAtomically(Controllers::FS& fs,
                                    const char* path,
                                    const char* temporaryPath,
                                    const uint8_t* data,
                                    size_t size) {
      lfs_file_t file;
      if (fs.FileOpen(&file, temporaryPath, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC) != 0) {
        return false;
      }

      bool ok = fs.FileWrite(&file, data, size) == static_cast<int>(size);
      if (fs.FileClose(&file) != 0) {
        ok = false;
      }
      if (!ok) {
        fs.FileDelete(temporaryPath);
        return false;
      }

      if (fs.Rename(temporaryPath, path) != 0) {
        fs.FileDelete(temporaryPath);
        return false;
      }
      return true;
    }
  }
}
