#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "components/ble/BondStorage.h"

using Pinetime::Controllers::BondStorage;
using Pinetime::Controllers::FS;

static int failures = 0;

#define CHECK(cond)                                                                                                                        \
  do {                                                                                                                                     \
    if (!(cond)) {                                                                                                                         \
      printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                                                                             \
      failures++;                                                                                                                          \
    }                                                                                                                                      \
  } while (0)

namespace {
  constexpr size_t headerSize = 12;
  constexpr size_t securitySize = 67;

  ble_addr_t Address() {
    ble_addr_t address = {};
    address.type = BLE_ADDR_RANDOM;
    for (size_t i = 0; i < sizeof address.val; i++) {
      address.val[i] = static_cast<uint8_t>(i + 1);
    }
    return address;
  }

  BondStorage::Data MakeData(uint8_t seed) {
    BondStorage::Data data = {};
    const ble_addr_t address = Address();
    data.ourSec.peer_addr = address;
    data.peerSec.peer_addr = address;
    data.ourSec.key_size = 16;
    data.peerSec.key_size = 16;
    data.ourSec.ltk_present = 1;
    data.peerSec.ltk_present = 1;
    data.ourSec.irk_present = 1;
    data.peerSec.irk_present = 1;
    data.ourSec.csrk_present = 1;
    data.peerSec.csrk_present = 1;
    data.ourSec.authenticated = 1;
    data.peerSec.authenticated = 1;
    data.ourSec.sc = 1;
    data.peerSec.sc = 1;

    for (size_t i = 0; i < 16; i++) {
      data.ourSec.ltk[i] = static_cast<uint8_t>(seed + i);
      data.peerSec.ltk[i] = static_cast<uint8_t>(seed + 0x40 + i);
      data.ourSec.irk[i] = static_cast<uint8_t>(seed + 0x80 + i);
      data.peerSec.irk[i] = static_cast<uint8_t>(seed + 0xC0 + i);
      data.ourSec.csrk[i] = static_cast<uint8_t>(seed + 0x20 + i);
      data.peerSec.csrk[i] = static_cast<uint8_t>(seed + 0x60 + i);
    }

    data.peerCount = 2;
    for (size_t i = 0; i < data.peerCount; i++) {
      data.cccds[i].peer_addr = address;
      data.cccds[i].chr_val_handle = static_cast<uint16_t>(0x20 + i * 0x10);
      data.cccds[i].flags = static_cast<uint16_t>(i + 1);
      data.cccds[i].value_changed = i;
    }
    return data;
  }

  bool SecurityEqual(const ble_store_value_sec& first, const ble_store_value_sec& second) {
    return first.peer_addr.type == second.peer_addr.type &&
           memcmp(first.peer_addr.val, second.peer_addr.val, sizeof first.peer_addr.val) == 0 && first.key_size == second.key_size &&
           first.ediv == second.ediv && first.rand_num == second.rand_num && memcmp(first.ltk, second.ltk, sizeof first.ltk) == 0 &&
           first.ltk_present == second.ltk_present && memcmp(first.irk, second.irk, sizeof first.irk) == 0 &&
           first.irk_present == second.irk_present && memcmp(first.csrk, second.csrk, sizeof first.csrk) == 0 &&
           first.csrk_present == second.csrk_present && first.authenticated == second.authenticated && first.sc == second.sc;
  }

  bool CccdEqual(const ble_store_value_cccd& first, const ble_store_value_cccd& second) {
    return first.peer_addr.type == second.peer_addr.type &&
           memcmp(first.peer_addr.val, second.peer_addr.val, sizeof first.peer_addr.val) == 0 &&
           first.chr_val_handle == second.chr_val_handle && first.flags == second.flags && first.value_changed == second.value_changed;
  }

  bool DataEqual(const BondStorage::Data& first, const BondStorage::Data& second) {
    if (!SecurityEqual(first.ourSec, second.ourSec) || !SecurityEqual(first.peerSec, second.peerSec) ||
        first.peerCount != second.peerCount) {
      return false;
    }
    for (size_t i = 0; i < first.peerCount; i++) {
      if (!CccdEqual(first.cccds[i], second.cccds[i])) {
        return false;
      }
    }
    return true;
  }

  uint32_t Crc32(const uint8_t* bytes, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++) {
      crc ^= bytes[i];
      for (int bit = 0; bit < 8; bit++) {
        crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0);
      }
    }
    return crc ^ 0xFFFFFFFFu;
  }

  void Seal(std::vector<uint8_t>& image) {
    const uint32_t crc = Crc32(image.data() + headerSize, image.size() - headerSize);
    for (size_t i = 0; i < 4; i++) {
      image[8 + i] = static_cast<uint8_t>(crc >> (i * 8));
    }
  }

  void CheckRejected(const std::vector<uint8_t>& bytes, const char* name) {
    FS fs;
    fs.files["/bond.dat"] = bytes;
    BondStorage storage(fs);
    BondStorage::Data output = MakeData(0xEE);
    const BondStorage::Data before = output;
    CHECK(!storage.Read(output));
    CHECK(DataEqual(output, before));
    printf("  rejected %s\n", name);
  }
}

int main() {
  {
    printf("a complete bond round-trips and an unchanged image is not rewritten\n");
    FS fs;
    BondStorage storage(fs);
    const auto original = MakeData(7);
    CHECK(storage.Write(original));
    CHECK(fs.HasFile("/bond.dat"));
    CHECK(!fs.HasFile("/bond.tmp"));
    CHECK(storage.Write(original));
    CHECK(fs.renameCalls == 1);

    BondStorage afterReboot(fs);
    BondStorage::Data restored = {};
    CHECK(afterReboot.Read(restored));
    CHECK(DataEqual(original, restored));
  }

  {
    printf("a Secure Connections LTK change is saved even when the old 16-byte prefix matches\n");
    FS fs;
    BondStorage storage(fs);
    auto first = MakeData(10);
    first.ourSec.ediv = first.peerSec.ediv = 0;
    first.ourSec.rand_num = first.peerSec.rand_num = 0;
    CHECK(storage.Write(first));

    auto second = first;
    second.ourSec.ltk[0] ^= 0xFF;
    CHECK(memcmp(&first.ourSec, &second.ourSec, 16) == 0);
    CHECK(!SecurityEqual(first.ourSec, second.ourSec));
    CHECK(storage.Write(second));
    CHECK(fs.renameCalls == 2);

    BondStorage afterReboot(fs);
    BondStorage::Data restored = {};
    CHECK(afterReboot.Read(restored));
    CHECK(SecurityEqual(second.ourSec, restored.ourSec));
  }

  {
    printf("a CCCD-only change is saved without changing either security record\n");
    FS fs;
    BondStorage storage(fs);
    const auto first = MakeData(20);
    CHECK(storage.Write(first));
    auto second = first;
    second.cccds[0].flags = 3;
    second.cccds[0].value_changed = 1;
    CHECK(SecurityEqual(first.ourSec, second.ourSec));
    CHECK(storage.Write(second));
    CHECK(fs.renameCalls == 2);

    BondStorage afterReboot(fs);
    BondStorage::Data restored = {};
    CHECK(afterReboot.Read(restored));
    CHECK(CccdEqual(second.cccds[0], restored.cccds[0]));
  }

  {
    printf("failed replacement writes preserve the previous complete bond\n");
    FS fs;
    BondStorage storage(fs);
    const auto original = MakeData(30);
    auto replacement = original;
    replacement.ourSec.ltk[3] ^= 0x55;
    CHECK(storage.Write(original));
    const auto originalBytes = fs.files["/bond.dat"];

    fs.failWriteCall = fs.writeCalls;
    CHECK(!storage.Write(replacement));
    CHECK(fs.files["/bond.dat"] == originalBytes);
    CHECK(!fs.HasFile("/bond.tmp"));
    fs.failWriteCall = -1;

    fs.shortWriteCall = fs.writeCalls;
    fs.shortWriteSize = 7;
    CHECK(!storage.Write(replacement));
    CHECK(fs.files["/bond.dat"] == originalBytes);
    CHECK(!fs.HasFile("/bond.tmp"));
    fs.shortWriteCall = -1;

    fs.failCloseCall = fs.closeCalls;
    CHECK(!storage.Write(replacement));
    CHECK(fs.files["/bond.dat"] == originalBytes);
    CHECK(!fs.HasFile("/bond.tmp"));
    fs.failCloseCall = -1;

    fs.failRename = true;
    CHECK(!storage.Write(replacement));
    CHECK(fs.files["/bond.dat"] == originalBytes);
    CHECK(!fs.HasFile("/bond.tmp"));
    fs.failRename = false;

    BondStorage afterReboot(fs);
    BondStorage::Data restored = {};
    CHECK(afterReboot.Read(restored));
    CHECK(DataEqual(original, restored));
  }

  {
    printf("truncation, trailing bytes, corruption and impossible counts are rejected whole\n");
    FS fs;
    BondStorage storage(fs);
    CHECK(storage.Write(MakeData(40)));
    const auto valid = fs.files["/bond.dat"];

    CheckRejected({}, "an empty file");
    auto bytes = valid;
    bytes.resize(5);
    CheckRejected(bytes, "a short header");
    bytes = valid;
    bytes.resize(bytes.size() - 1);
    CheckRejected(bytes, "a truncated payload");
    bytes = valid;
    bytes.push_back(0);
    CheckRejected(bytes, "a trailing byte");
    bytes = valid;
    bytes[0] ^= 0xFF;
    CheckRejected(bytes, "bad magic");
    bytes = valid;
    bytes[4] = 2;
    CheckRejected(bytes, "an unknown version");
    bytes = valid;
    bytes.back() ^= 0x80;
    CheckRejected(bytes, "a bad CRC");
    bytes = valid;
    bytes[headerSize + 2 * securitySize] = 0xFF;
    Seal(bytes);
    CheckRejected(bytes, "an excessive CCCD count with a valid CRC");
    bytes = valid;
    bytes[headerSize + securitySize + 1] ^= 0xFF;
    Seal(bytes);
    CheckRejected(bytes, "security records for different peers");
    bytes = valid;
    bytes[headerSize] = BLE_ADDR_PUBLIC_ID;
    bytes[headerSize + securitySize] = BLE_ADDR_PUBLIC_ID;
    Seal(bytes);
    CheckRejected(bytes, "an address type NimBLE cannot restore");
    bytes = valid;
    bytes[headerSize + securitySize - 1] |= 0x80;
    Seal(bytes);
    CheckRejected(bytes, "unknown security flags");
  }

  {
    printf("read and close failures never return partial data\n");
    FS fs;
    BondStorage storage(fs);
    CHECK(storage.Write(MakeData(50)));
    const auto valid = fs.files["/bond.dat"];

    FS shortHeaderFs;
    shortHeaderFs.files["/bond.dat"] = valid;
    shortHeaderFs.shortReadCall = 0;
    shortHeaderFs.shortReadSize = 3;
    BondStorage shortHeaderStorage(shortHeaderFs);
    BondStorage::Data output = {};
    CHECK(!shortHeaderStorage.Read(output));

    FS shortPayloadFs;
    shortPayloadFs.files["/bond.dat"] = valid;
    shortPayloadFs.shortReadCall = 1;
    shortPayloadFs.shortReadSize = 4;
    BondStorage shortPayloadStorage(shortPayloadFs);
    CHECK(!shortPayloadStorage.Read(output));

    FS failedReadFs;
    failedReadFs.files["/bond.dat"] = valid;
    failedReadFs.failReadCall = 1;
    BondStorage failedReadStorage(failedReadFs);
    CHECK(!failedReadStorage.Read(output));

    FS failedCloseFs;
    failedCloseFs.files["/bond.dat"] = valid;
    failedCloseFs.failCloseCall = 0;
    BondStorage failedCloseStorage(failedCloseFs);
    CHECK(!failedCloseStorage.Read(output));
  }

  {
    printf("deleting a replaced bond also invalidates the comparison cache\n");
    FS fs;
    BondStorage storage(fs);
    const auto data = MakeData(60);
    CHECK(storage.Write(data));
    storage.Delete();
    CHECK(!fs.HasFile("/bond.dat"));
    CHECK(!fs.HasFile("/bond.tmp"));
    CHECK(storage.Write(data));
    CHECK(fs.renameCalls == 2);
    CHECK(fs.HasFile("/bond.dat"));
  }

  if (failures == 0) {
    printf("all bond storage tests passed\n");
    return 0;
  }
  printf("%d bond storage checks failed\n", failures);
  return 1;
}
