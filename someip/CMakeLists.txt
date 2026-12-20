# SOME/IP ClusterDiagnostics service and test client (C++17, vsomeip3).
# Separate process from cluster-core; talks to it over the core's local
# diagnostics socket only.
find_package(Threads REQUIRED)

add_library(cluster_someip_payload STATIC src/payload.cpp src/core_client.cpp)
target_include_directories(cluster_someip_payload PUBLIC src)
target_compile_features(cluster_someip_payload PUBLIC cxx_std_17)
target_compile_options(cluster_someip_payload PRIVATE -Wall -Wextra -Wpedantic -Wshadow $<$<BOOL:${CLUSTER_WERROR}>:-Werror>)

add_executable(cluster-someip src/service_main.cpp)
target_link_libraries(cluster-someip PRIVATE cluster_someip_payload vsomeip3 Threads::Threads)
target_compile_options(cluster-someip PRIVATE -Wall -Wextra $<$<BOOL:${CLUSTER_WERROR}>:-Werror>)

add_executable(cluster-someip-client src/client_main.cpp)
target_link_libraries(cluster-someip-client PRIVATE cluster_someip_payload vsomeip3 Threads::Threads)
target_compile_options(cluster-someip-client PRIVATE -Wall -Wextra $<$<BOOL:${CLUSTER_WERROR}>:-Werror>)

install(TARGETS cluster-someip cluster-someip-client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES config/vsomeip-cluster.json config/vsomeip-client.json
        DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/cluster)

if(CLUSTER_BUILD_TESTS)
  add_executable(test_someip_payload tests/test_payload.cpp)
  target_link_libraries(test_someip_payload PRIVATE cluster_someip_payload)
  add_test(NAME unit.someip_payload COMMAND test_someip_payload)
  set_tests_properties(unit.someip_payload PROPERTIES LABELS "unit;someip" TIMEOUT 30)

  add_test(NAME integration.someip
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/someip_service_test.sh $<TARGET_FILE_DIR:cluster-core>
            $<TARGET_FILE_DIR:cluster-someip> ${CMAKE_CURRENT_SOURCE_DIR}/config)
  set_tests_properties(integration.someip PROPERTIES LABELS "integration;someip" TIMEOUT 120 SKIP_RETURN_CODE 77)
endif()
