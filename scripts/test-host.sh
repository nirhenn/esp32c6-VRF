#!/bin/sh
set -eu

PROJECT_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD_DIR="$PROJECT_ROOT/build/host-tests"
TEST_BINARY="$BUILD_DIR/test_simulated_zones"
ZONE_TYPES_BINARY="$BUILD_DIR/test_zone_types"
ZONE_REGISTRY_BINARY="$BUILD_DIR/test_zone_registry"
COMMAND_QUEUE_BINARY="$BUILD_DIR/test_hvac_command_queue"
PERSISTENCE_BINARY="$BUILD_DIR/test_zone_persistence"
SCENARIOS_BINARY="$BUILD_DIR/test_zone_scenarios"
CCM_STATUS_PARSER_BINARY="$BUILD_DIR/test_ccm15_status_parser"
CCM_INVENTORY_BINARY="$BUILD_DIR/test_ccm15_inventory"
CCM_WORKER_BINARY="$BUILD_DIR/test_ccm15_worker"
CCM_SUSTAINED_BINARY="$BUILD_DIR/test_ccm15_sustained"
CCM_DIALECT_BINARY="$BUILD_DIR/test_ccm15_dialect"
CCM_DISCOVERY_BINARY="$BUILD_DIR/test_ccm15_discovery"
UI_CORE_BINARY="$BUILD_DIR/test_ui_core"
HVAC_CCM_BINARY="$BUILD_DIR/test_hvac_backend_ccm15"
HVAC_ELECTRA_BINARY="$BUILD_DIR/test_hvac_backend_electra_cloud"
ELECTRA_HTTP_TRANSPORT_BINARY="$BUILD_DIR/test_electra_http_transport"
ELECTRA_BENCHMARK_BINARY="$BUILD_DIR/test_electra_benchmark"

mkdir -p "$BUILD_DIR"

${CXX:-c++} -std=c++17 -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/hvac_backend/include" \
    "$PROJECT_ROOT/tests/host/test_hvac_backend.cpp" \
    "$PROJECT_ROOT/components/hvac_backend/backend_contract.cpp" \
    "$PROJECT_ROOT/components/hvac_backend/ccm15_backend.cpp" \
    -o "$HVAC_CCM_BINARY"

"$HVAC_CCM_BINARY"

${CXX:-c++} -std=c++17 -Wall -Wextra -Werror -DTEST_ELECTRA_CLOUD \
    -I"$PROJECT_ROOT/components/hvac_backend/include" \
    "$PROJECT_ROOT/tests/host/test_hvac_backend.cpp" \
    "$PROJECT_ROOT/components/hvac_backend/backend_contract.cpp" \
    "$PROJECT_ROOT/components/hvac_backend/electra_cloud_backend.cpp" \
    -o "$HVAC_ELECTRA_BINARY"

"$HVAC_ELECTRA_BINARY"

${CXX:-c++} -std=c++17 -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/electra_cloud/include" \
    "$PROJECT_ROOT/tests/host/test_electra_http_transport.cpp" \
    "$PROJECT_ROOT/components/electra_cloud/http_transport.cpp" \
    -o "$ELECTRA_HTTP_TRANSPORT_BINARY"

"$ELECTRA_HTTP_TRANSPORT_BINARY"

${CXX:-c++} -std=c++17 -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/electra_cloud/include" \
    "$PROJECT_ROOT/tests/host/test_electra_benchmark.cpp" \
    "$PROJECT_ROOT/components/electra_cloud/benchmark.cpp" \
    -o "$ELECTRA_BENCHMARK_BINARY"

"$ELECTRA_BENCHMARK_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/main" \
    "$PROJECT_ROOT/tests/host/test_simulated_zones.cpp" \
    "$PROJECT_ROOT/main/simulated_zones.cpp" \
    -o "$TEST_BINARY"

"$TEST_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    -o "$ZONE_TYPES_BINARY"

"$ZONE_TYPES_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_zone_registry.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_registry.cpp" \
    -o "$ZONE_REGISTRY_BINARY"

"$ZONE_REGISTRY_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_hvac_command_queue.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_registry.cpp" \
    "$PROJECT_ROOT/components/zone_core/hvac_command_queue.cpp" \
    -o "$COMMAND_QUEUE_BINARY"

"$COMMAND_QUEUE_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_zone_persistence.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_registry.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_persistence.cpp" \
    -o "$PERSISTENCE_BINARY"

"$PERSISTENCE_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_zone_scenarios.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_registry.cpp" \
    "$PROJECT_ROOT/components/zone_core/hvac_command_queue.cpp" \
    -o "$SCENARIOS_BINARY"

"$SCENARIOS_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ui_core/include" \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_ui_core.cpp" \
    "$PROJECT_ROOT/components/ui_core/ui_model.cpp" \
    "$PROJECT_ROOT/components/ui_core/ui_action_queue.cpp" \
    "$PROJECT_ROOT/components/ui_core/setup_flow.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    -o "$UI_CORE_BINARY"

"$UI_CORE_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ccm15/include" \
    "$PROJECT_ROOT/tests/host/test_ccm15_status_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/status_parser.cpp" \
    -o "$CCM_STATUS_PARSER_BINARY"

"$CCM_STATUS_PARSER_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ccm15/include" \
    "$PROJECT_ROOT/tests/host/test_ccm15_dialect.cpp" \
    "$PROJECT_ROOT/components/ccm15/status_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/dialect_parser.cpp" \
    -o "$CCM_DIALECT_BINARY"

"$CCM_DIALECT_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ccm15/include" \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_ccm15_discovery.cpp" \
    "$PROJECT_ROOT/components/ccm15/status_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/dialect_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/discovery.cpp" \
    -o "$CCM_DISCOVERY_BINARY"

"$CCM_DISCOVERY_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ccm15/include" \
    "$PROJECT_ROOT/tests/host/test_ccm15_inventory.cpp" \
    "$PROJECT_ROOT/components/ccm15/inventory_reconciler.cpp" \
    -o "$CCM_INVENTORY_BINARY"

"$CCM_INVENTORY_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ccm15/include" \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_ccm15_worker.cpp" \
    "$PROJECT_ROOT/components/ccm15/status_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/dialect_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/worker.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_registry.cpp" \
    "$PROJECT_ROOT/components/zone_core/hvac_command_queue.cpp" \
    -o "$CCM_WORKER_BINARY"

"$CCM_WORKER_BINARY"

${CXX:-c++} -std=c++17 -pthread -Wall -Wextra -Werror \
    -I"$PROJECT_ROOT/components/ccm15/include" \
    -I"$PROJECT_ROOT/components/zone_core/include" \
    "$PROJECT_ROOT/tests/host/test_ccm15_sustained.cpp" \
    "$PROJECT_ROOT/components/ccm15/status_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/dialect_parser.cpp" \
    "$PROJECT_ROOT/components/ccm15/worker.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_types.cpp" \
    "$PROJECT_ROOT/components/zone_core/zone_registry.cpp" \
    "$PROJECT_ROOT/components/zone_core/hvac_command_queue.cpp" \
    -o "$CCM_SUSTAINED_BINARY"

"$CCM_SUSTAINED_BINARY"
"$PROJECT_ROOT/scripts/test-ccm15-simulator.sh"
"$PROJECT_ROOT/scripts/test-profile-composition.sh"
echo "Host tests passed"

"$PROJECT_ROOT/scripts/test-electra-stage-d.sh"
