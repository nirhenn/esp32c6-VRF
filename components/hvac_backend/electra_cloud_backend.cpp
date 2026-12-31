#include "hvac_backend/backend.h"

namespace hvac_backend {
namespace {

constexpr Descriptor kDescriptor{
    Kind::kElectraCloud,
    "electra-cloud",
    "Electra Smart",
    "verified HTTPS cloud",
    true,
    true,
};

}  // namespace

const Descriptor &SelectedBackendDescriptor()
{
    return kDescriptor;
}

}  // namespace hvac_backend
