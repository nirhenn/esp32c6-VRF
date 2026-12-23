#include "hvac_backend/backend.h"

namespace hvac_backend {
namespace {

constexpr Descriptor kDescriptor{
    Kind::kCcm15,
    "ccm15",
    "CCM-15",
    "local HTTP",
    false,
    false,
};

}  // namespace

const Descriptor &SelectedBackendDescriptor()
{
    return kDescriptor;
}

}  // namespace hvac_backend
