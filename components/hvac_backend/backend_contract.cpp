#include "hvac_backend/backend.h"

#include <cstring>

namespace hvac_backend {

bool IsValidDescriptor(const Descriptor &descriptor)
{
    if (descriptor.id == nullptr || descriptor.display_name == nullptr ||
        descriptor.transport_name == nullptr || descriptor.id[0] == '\0' ||
        descriptor.display_name[0] == '\0' ||
        descriptor.transport_name[0] == '\0') {
        return false;
    }

    if (descriptor.kind == Kind::kCcm15) {
        return std::strcmp(descriptor.id, "ccm15") == 0 &&
               !descriptor.cloud_dependent &&
               !descriptor.whole_degree_setpoints;
    }

    if (descriptor.kind == Kind::kElectraCloud) {
        return std::strcmp(descriptor.id, "electra-cloud") == 0 &&
               descriptor.cloud_dependent &&
               descriptor.whole_degree_setpoints;
    }

    return false;
}

}  // namespace hvac_backend
