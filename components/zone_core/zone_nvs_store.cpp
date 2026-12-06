#include "zone_core/zone_nvs_store.h"

#include <cstring>

namespace zone_core {
namespace {

const char *KeyForSlot(std::size_t slot)
{
    switch (slot) {
        case 0:
            return "config_a";
        case 1:
            return "config_b";
        default:
            return nullptr;
    }
}

Status MapNvsError(esp_err_t error)
{
    if (error == ESP_OK) {
        return Status::kOk;
    }
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        return Status::kNotFound;
    }
    if (error == ESP_ERR_NVS_INVALID_LENGTH) {
        return Status::kCapacityExceeded;
    }
    return Status::kStorageError;
}

}  // namespace

NvsZoneBlobStore::~NvsZoneBlobStore()
{
    Close();
}

Status NvsZoneBlobStore::Open(const char *name_space)
{
    if (name_space == nullptr || name_space[0] == '\0' ||
        std::memchr(name_space, '\0', 16) == nullptr) {
        return Status::kInvalidArgument;
    }
    Close();
    return MapNvsError(nvs_open(name_space, NVS_READWRITE, &handle_));
}

void NvsZoneBlobStore::Close()
{
    if (handle_ != 0) {
        nvs_close(handle_);
        handle_ = 0;
    }
}

Status NvsZoneBlobStore::Read(std::size_t slot, uint8_t *data,
                              std::size_t capacity, std::size_t *size)
{
    const char *key = KeyForSlot(slot);
    if (handle_ == 0 || key == nullptr || data == nullptr || size == nullptr) {
        return Status::kInvalidArgument;
    }
    std::size_t stored_size = 0;
    esp_err_t result = nvs_get_blob(handle_, key, nullptr, &stored_size);
    if (result != ESP_OK) {
        return MapNvsError(result);
    }
    if (stored_size > capacity) {
        return Status::kCapacityExceeded;
    }
    result = nvs_get_blob(handle_, key, data, &stored_size);
    if (result == ESP_OK) {
        *size = stored_size;
    }
    return MapNvsError(result);
}

Status NvsZoneBlobStore::Write(std::size_t slot, const uint8_t *data,
                               std::size_t size)
{
    const char *key = KeyForSlot(slot);
    if (handle_ == 0 || key == nullptr || data == nullptr || size == 0 ||
        size > kMaxZonePersistenceRecordSize) {
        return Status::kInvalidArgument;
    }
    esp_err_t result = nvs_set_blob(handle_, key, data, size);
    if (result == ESP_OK) {
        result = nvs_commit(handle_);
    }
    return MapNvsError(result);
}

}  // namespace zone_core
