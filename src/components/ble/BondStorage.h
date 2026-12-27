#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#define min // workaround: nimble's min/max macros conflict with libstdc++
#define max
#include <host/ble_store.h>
#undef max
#undef min

#include "components/fs/FS.h"

namespace Pinetime {
  namespace Controllers {
    /// The flash representation of the single bond used by InfiniTime.
    ///
    /// NimBLE's structs contain ABI-dependent padding and bitfields. The wire format below writes
    /// each field explicitly, so a file is never interpreted using a different compiler layout.
    /// Writes go to a temporary file and are renamed only after the complete image reaches flash.
    class BondStorage {
    public:
      static constexpr size_t maxCccds = MYNEWT_VAL(BLE_STORE_MAX_CCCDS);

      struct Data {
        ble_store_value_sec ourSec = {};
        ble_store_value_sec peerSec = {};
        uint8_t peerCount = 0;
        std::array<ble_store_value_cccd, maxCccds> cccds = {};
      };

      explicit BondStorage(FS& fs) : fs {fs} {
      }

      /// Writes a complete new image, or returns true without touching flash if it is unchanged.
      bool Write(const Data& data);
      /// Reads and validates the whole image before changing the caller's data.
      bool Read(Data& data);
      /// Removes both the live and temporary images and forgets the cached comparison image.
      void Delete();
      void Invalidate();

    private:
      static constexpr size_t headerSize = 12;
      static constexpr size_t securitySize = 67;
      static constexpr size_t cccdSize = 12;
      static constexpr size_t maxPayloadSize = 2 * securitySize + 1 + maxCccds * cccdSize;
      static constexpr size_t maxFileSize = headerSize + maxPayloadSize;
      using Image = std::array<uint8_t, maxFileSize>;

      FS& fs;
      Image lastImage = {};
      size_t lastImageSize = 0;
      bool hasLastImage = false;

      static bool Encode(const Data& data, Image& image, size_t& imageSize);
      static bool Decode(const uint8_t* payload, size_t payloadSize, Data& data);
      static bool EncodeSecurity(const ble_store_value_sec& sec, uint8_t*& out);
      static bool DecodeSecurity(const uint8_t*& in, ble_store_value_sec& sec);
      static bool EncodeCccd(const ble_store_value_cccd& cccd, uint8_t*& out);
      static bool DecodeCccd(const uint8_t*& in, ble_store_value_cccd& cccd);
      static uint32_t Crc32(const uint8_t* bytes, size_t size);
    };
  }
}
