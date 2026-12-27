#include "components/ble/BondStorage.h"

#include <cstring>

namespace {
  constexpr uint32_t bondMagic = 0x444e4f42; // "BOND" when written little endian
  constexpr uint16_t bondVersion = 1;
  constexpr const char* bondPath = "/bond.dat";
  constexpr const char* temporaryBondPath = "/bond.tmp";

  constexpr uint8_t ltkPresent = 1 << 0;
  constexpr uint8_t irkPresent = 1 << 1;
  constexpr uint8_t csrkPresent = 1 << 2;
  constexpr uint8_t authenticated = 1 << 3;
  constexpr uint8_t secureConnections = 1 << 4;
  constexpr uint8_t knownSecurityFlags = ltkPresent | irkPresent | csrkPresent | authenticated | secureConnections;

  void Put16(uint8_t*& out, uint16_t value) {
    *out++ = static_cast<uint8_t>(value);
    *out++ = static_cast<uint8_t>(value >> 8);
  }

  void Put32(uint8_t*& out, uint32_t value) {
    for (int i = 0; i < 4; i++) {
      *out++ = static_cast<uint8_t>(value >> (i * 8));
    }
  }

  void Put64(uint8_t*& out, uint64_t value) {
    for (int i = 0; i < 8; i++) {
      *out++ = static_cast<uint8_t>(value >> (i * 8));
    }
  }

  uint16_t Get16(const uint8_t*& in) {
    uint16_t value = *in++;
    value |= static_cast<uint16_t>(*in++) << 8;
    return value;
  }

  uint32_t Get32(const uint8_t*& in) {
    uint32_t value = 0;
    for (int i = 0; i < 4; i++) {
      value |= static_cast<uint32_t>(*in++) << (i * 8);
    }
    return value;
  }

  uint64_t Get64(const uint8_t*& in) {
    uint64_t value = 0;
    for (int i = 0; i < 8; i++) {
      value |= static_cast<uint64_t>(*in++) << (i * 8);
    }
    return value;
  }

  void PutBytes(uint8_t*& out, const uint8_t* bytes, size_t size) {
    memcpy(out, bytes, size);
    out += size;
  }

  void GetBytes(const uint8_t*& in, uint8_t* bytes, size_t size) {
    memcpy(bytes, in, size);
    in += size;
  }

  bool SameAddress(const ble_addr_t& first, const ble_addr_t& second) {
    return first.type == second.type && memcmp(first.val, second.val, sizeof first.val) == 0;
  }

  bool ValidAddress(const ble_addr_t& address) {
    // These are the only types accepted by ble_store_write_our_sec and ble_store_write_peer_sec.
    // Identity-address types are normalized to one of these before NimBLE stores a record.
    return address.type == BLE_ADDR_PUBLIC || address.type == BLE_ADDR_RANDOM;
  }

  bool ValidSecurity(const ble_store_value_sec& sec) {
    return ValidAddress(sec.peer_addr) && sec.key_size <= 16 && (sec.ltk_present || sec.irk_present || sec.csrk_present);
  }
}

using namespace Pinetime::Controllers;

static_assert(BondStorage::maxCccds > 0 && BondStorage::maxCccds <= 255, "The bond count must fit in one byte");

bool BondStorage::EncodeSecurity(const ble_store_value_sec& sec, uint8_t*& out) {
  if (!ValidSecurity(sec)) {
    return false;
  }

  *out++ = sec.peer_addr.type;
  PutBytes(out, sec.peer_addr.val, sizeof sec.peer_addr.val);
  *out++ = sec.key_size;
  Put16(out, sec.ediv);
  Put64(out, sec.rand_num);
  PutBytes(out, sec.ltk, sizeof sec.ltk);
  PutBytes(out, sec.irk, sizeof sec.irk);
  PutBytes(out, sec.csrk, sizeof sec.csrk);

  uint8_t flags = 0;
  if (sec.ltk_present) {
    flags |= ltkPresent;
  }
  if (sec.irk_present) {
    flags |= irkPresent;
  }
  if (sec.csrk_present) {
    flags |= csrkPresent;
  }
  if (sec.authenticated) {
    flags |= authenticated;
  }
  if (sec.sc) {
    flags |= secureConnections;
  }
  *out++ = flags;
  return true;
}

bool BondStorage::DecodeSecurity(const uint8_t*& in, ble_store_value_sec& sec) {
  sec = {};
  sec.peer_addr.type = *in++;
  GetBytes(in, sec.peer_addr.val, sizeof sec.peer_addr.val);
  sec.key_size = *in++;
  sec.ediv = Get16(in);
  sec.rand_num = Get64(in);
  GetBytes(in, sec.ltk, sizeof sec.ltk);
  GetBytes(in, sec.irk, sizeof sec.irk);
  GetBytes(in, sec.csrk, sizeof sec.csrk);

  const uint8_t flags = *in++;
  if ((flags & ~knownSecurityFlags) != 0) {
    return false;
  }
  sec.ltk_present = (flags & ltkPresent) != 0;
  sec.irk_present = (flags & irkPresent) != 0;
  sec.csrk_present = (flags & csrkPresent) != 0;
  sec.authenticated = (flags & authenticated) != 0;
  sec.sc = (flags & secureConnections) != 0;
  return ValidSecurity(sec);
}

bool BondStorage::EncodeCccd(const ble_store_value_cccd& cccd, uint8_t*& out) {
  if (!ValidAddress(cccd.peer_addr)) {
    return false;
  }

  *out++ = cccd.peer_addr.type;
  PutBytes(out, cccd.peer_addr.val, sizeof cccd.peer_addr.val);
  Put16(out, cccd.chr_val_handle);
  Put16(out, cccd.flags);
  *out++ = cccd.value_changed ? 1 : 0;
  return true;
}

bool BondStorage::DecodeCccd(const uint8_t*& in, ble_store_value_cccd& cccd) {
  cccd = {};
  cccd.peer_addr.type = *in++;
  GetBytes(in, cccd.peer_addr.val, sizeof cccd.peer_addr.val);
  cccd.chr_val_handle = Get16(in);
  cccd.flags = Get16(in);
  const uint8_t valueChanged = *in++;
  if (!ValidAddress(cccd.peer_addr) || valueChanged > 1) {
    return false;
  }
  cccd.value_changed = valueChanged;
  return true;
}

bool BondStorage::Encode(const Data& data, Image& image, size_t& imageSize) {
  if (data.peerCount > maxCccds || !SameAddress(data.ourSec.peer_addr, data.peerSec.peer_addr)) {
    return false;
  }

  image.fill(0);
  uint8_t* out = image.data() + headerSize;
  if (!EncodeSecurity(data.ourSec, out) || !EncodeSecurity(data.peerSec, out)) {
    return false;
  }
  *out++ = data.peerCount;
  for (size_t i = 0; i < data.peerCount; i++) {
    if (!SameAddress(data.ourSec.peer_addr, data.cccds[i].peer_addr) || !EncodeCccd(data.cccds[i], out)) {
      return false;
    }
  }

  const size_t payloadSize = static_cast<size_t>(out - (image.data() + headerSize));
  uint8_t* header = image.data();
  Put32(header, bondMagic);
  Put16(header, bondVersion);
  Put16(header, static_cast<uint16_t>(payloadSize));
  Put32(header, Crc32(image.data() + headerSize, payloadSize));
  imageSize = headerSize + payloadSize;
  return true;
}

bool BondStorage::Decode(const uint8_t* payload, size_t payloadSize, Data& data) {
  if (payloadSize < 2 * securitySize + 1) {
    return false;
  }

  Data parsed = {};
  const uint8_t* in = payload;
  if (!DecodeSecurity(in, parsed.ourSec) || !DecodeSecurity(in, parsed.peerSec) ||
      !SameAddress(parsed.ourSec.peer_addr, parsed.peerSec.peer_addr)) {
    return false;
  }

  const uint8_t peerCount = *in++;
  const size_t expectedSize = 2 * securitySize + 1 + static_cast<size_t>(peerCount) * cccdSize;
  if (peerCount > maxCccds || payloadSize != expectedSize) {
    return false;
  }

  parsed.peerCount = peerCount;
  for (size_t i = 0; i < peerCount; i++) {
    if (!DecodeCccd(in, parsed.cccds[i]) || !SameAddress(parsed.ourSec.peer_addr, parsed.cccds[i].peer_addr)) {
      return false;
    }
  }

  data = parsed;
  return true;
}

uint32_t BondStorage::Crc32(const uint8_t* bytes, size_t size) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < size; i++) {
    crc ^= bytes[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0);
    }
  }
  return crc ^ 0xFFFFFFFFu;
}

bool BondStorage::Write(const Data& data) {
  Image image = {};
  size_t imageSize = 0;
  if (!Encode(data, image, imageSize)) {
    return false;
  }

  // Comparing the complete wire image covers both security keys and CCCD-only changes without
  // comparing padding or assuming that the LTK starts at a particular struct offset.
  if (hasLastImage && imageSize == lastImageSize && memcmp(image.data(), lastImage.data(), imageSize) == 0) {
    return true;
  }

  lfs_file_t file;
  if (fs.FileOpen(&file, temporaryBondPath, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC) != 0) {
    return false;
  }

  bool ok = fs.FileWrite(&file, image.data(), imageSize) == static_cast<int>(imageSize);
  if (fs.FileClose(&file) != 0) {
    ok = false;
  }
  if (!ok) {
    fs.FileDelete(temporaryBondPath);
    return false;
  }

  // littlefs rename is atomic. Until it succeeds, the previous bond.dat remains the valid image.
  if (fs.Rename(temporaryBondPath, bondPath) != 0) {
    fs.FileDelete(temporaryBondPath);
    return false;
  }

  memcpy(lastImage.data(), image.data(), imageSize);
  lastImageSize = imageSize;
  hasLastImage = true;
  return true;
}

bool BondStorage::Read(Data& data) {
  lfs_file_t file;
  if (fs.FileOpen(&file, bondPath, LFS_O_RDONLY) != 0) {
    Invalidate();
    return false;
  }

  Image image = {};
  size_t imageSize = 0;
  uint32_t expectedCrc = 0;
  uint16_t payloadSize = 0;
  bool ok = fs.FileRead(&file, image.data(), headerSize) == static_cast<int>(headerSize);

  if (ok) {
    const uint8_t* header = image.data();
    const uint32_t magic = Get32(header);
    const uint16_t version = Get16(header);
    payloadSize = Get16(header);
    expectedCrc = Get32(header);
    ok = magic == bondMagic && version == bondVersion && payloadSize <= maxPayloadSize;
  }

  if (ok) {
    ok = fs.FileRead(&file, image.data() + headerSize, payloadSize) == static_cast<int>(payloadSize);
  }
  if (ok) {
    uint8_t trailingByte;
    // A valid image ends exactly after its declared payload. This also rejects a short read that
    // happens to leave stale bytes in the destination buffer.
    ok = fs.FileRead(&file, &trailingByte, 1) == 0;
  }
  if (fs.FileClose(&file) != 0) {
    ok = false;
  }

  if (ok) {
    imageSize = headerSize + payloadSize;
    ok = Crc32(image.data() + headerSize, payloadSize) == expectedCrc;
  }

  Data parsed = {};
  if (ok) {
    ok = Decode(image.data() + headerSize, payloadSize, parsed);
  }
  if (!ok) {
    Invalidate();
    return false;
  }

  data = parsed;
  memcpy(lastImage.data(), image.data(), imageSize);
  lastImageSize = imageSize;
  hasLastImage = true;
  return true;
}

void BondStorage::Delete() {
  fs.FileDelete(bondPath);
  fs.FileDelete(temporaryBondPath);
  Invalidate();
}

void BondStorage::Invalidate() {
  lastImage.fill(0);
  lastImageSize = 0;
  hasLastImage = false;
}
