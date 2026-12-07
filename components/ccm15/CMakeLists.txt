idf_component_register(
    SRCS "dialect_parser.cpp" "discovery.cpp" "inventory_reconciler.cpp" "status_parser.cpp" "worker.cpp"
    INCLUDE_DIRS "include"
    REQUIRES zone_core
)
