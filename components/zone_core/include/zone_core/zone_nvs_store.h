#pragma once

#include <cstddef>
#include <cstdint>

#include "nvs.h"
#include "zone_core/zone_persistence.h"

namespace zone_core {

class NvsZoneBlobStore : public ZoneBlobStore {
public:
    NvsZoneBlobStore() = default;
    ~NvsZoneBlobStore() override;

    Status Open(const char *name_space = "zone_cfg");
    void Close();
    Status Read(std::size_t slot, uint8_t *data, std::size_t capacity,
                std::size_t *size) override;
    Status Write(std::size_t slot, const uint8_t *data,
                 std::size_t size) override;

private:
    nvs_handle_t handle_ = 0;
};

}  // namespace zone_core
