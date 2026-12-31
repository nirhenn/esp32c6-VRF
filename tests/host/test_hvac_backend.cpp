#include <cassert>
#include <cstring>

#include "hvac_backend/backend.h"

int main()
{
    using namespace hvac_backend;

    const Descriptor &selected = SelectedBackendDescriptor();
    assert(IsValidDescriptor(selected));
#if defined(TEST_ELECTRA_CLOUD)
    assert(selected.kind == Kind::kElectraCloud);
    assert(std::strcmp(selected.id, "electra-cloud") == 0);
    assert(selected.cloud_dependent);
    assert(selected.whole_degree_setpoints);
#else
    assert(selected.kind == Kind::kCcm15);
    assert(std::strcmp(selected.id, "ccm15") == 0);
    assert(!selected.cloud_dependent);
    assert(!selected.whole_degree_setpoints);
#endif
    return 0;
}
