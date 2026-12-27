#pragma once

#include <cstddef>
#include <cstdint>

constexpr uint8_t BLE_UUID_TYPE_16 = 16;
constexpr uint16_t BLE_GATT_CHR_F_READ = 0x0002;
constexpr uint16_t BLE_GATT_CHR_F_NOTIFY = 0x0010;
constexpr uint8_t BLE_GATT_SVC_TYPE_PRIMARY = 1;
constexpr uint16_t BLE_HS_CONN_HANDLE_NONE = 0xffff;
constexpr uint8_t BLE_ATT_ERR_UNLIKELY = 0x0e;
constexpr uint8_t BLE_ATT_ERR_INSUFFICIENT_RES = 0x11;

struct ble_uuid_t {
  uint8_t type;
};

struct ble_uuid16_t {
  ble_uuid_t u;
  uint16_t value;
};

struct os_mbuf {
  uint8_t data[16];
  size_t size = 0;
  bool allocated = false;
  bool consumed = false;
};

struct ble_gatt_access_ctxt {
  uint8_t op = 0;
  os_mbuf* om = nullptr;
};

struct ble_gatt_chr_def {
  const ble_uuid_t* uuid = nullptr;
  int (*access_cb)(uint16_t, uint16_t, ble_gatt_access_ctxt*, void*) = nullptr;
  void* arg = nullptr;
  uint16_t flags = 0;
  uint16_t* val_handle = nullptr;
};

struct ble_gatt_svc_def {
  uint8_t type = 0;
  const ble_uuid_t* uuid = nullptr;
  const ble_gatt_chr_def* characteristics = nullptr;
};

int ble_gatts_count_cfg(const ble_gatt_svc_def* services);
int ble_gatts_add_svcs(const ble_gatt_svc_def* services);
int os_mbuf_append(os_mbuf* om, const void* data, uint16_t length);
void os_mbuf_free_chain(os_mbuf* om);
os_mbuf* ble_hs_mbuf_from_flat(const void* data, uint16_t length);
int ble_gattc_notify_custom(uint16_t connectionHandle, uint16_t attributeHandle, os_mbuf* om);
