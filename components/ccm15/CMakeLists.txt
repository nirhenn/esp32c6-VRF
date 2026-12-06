idf_component_register(
    SRCS "inventory_reconciler.cpp" "status_parser.cpp" "worker.cpp"
    INCLUDE_DIRS "include"
    REQUIRES zone_core
)
