# Qt/QML display. Separate process: receives CLUSTER_GAUGES / CLUSTER_TELLTALES
# over SocketCAN and links only the protocol + SocketCAN libraries, never the
# core logic.
set(CMAKE_AUTOMOC ON)

add_library(cluster_display_model STATIC src/ClusterModel.cpp src/ClusterModel.h)
target_include_directories(cluster_display_model PUBLIC src)
target_link_libraries(cluster_display_model PUBLIC Qt6::Core cluster_proto)
target_compile_features(cluster_display_model PUBLIC cxx_std_17)
target_compile_options(cluster_display_model PRIVATE -Wall -Wextra $<$<BOOL:${CLUSTER_WERROR}>:-Werror>)

add_executable(cluster-display src/main.cpp src/CanReader.cpp src/CanReader.h)
qt_add_resources(cluster-display "qml" PREFIX "/" FILES
  qml/Main.qml qml/Gauge.qml qml/Telltale.qml qml/TurnArrow.qml)
target_link_libraries(cluster-display PRIVATE cluster_display_model cluster_canio Qt6::Gui Qt6::Qml Qt6::Quick)
target_compile_options(cluster-display PRIVATE -Wall -Wextra $<$<BOOL:${CLUSTER_WERROR}>:-Werror>)
install(TARGETS cluster-display RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(CLUSTER_BUILD_TESTS)
  add_executable(tst_clustermodel tests/tst_clustermodel.cpp)
  target_link_libraries(tst_clustermodel PRIVATE cluster_display_model Qt6::Test)
  add_test(NAME unit.display_model COMMAND tst_clustermodel)
  set_tests_properties(unit.display_model PROPERTIES LABELS "unit;display" TIMEOUT 30)

  add_test(NAME display.offscreen
    COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/offscreen_render_test.sh $<TARGET_FILE:cluster-display>
            ${CMAKE_BINARY_DIR}/display-screenshots)
  set_tests_properties(display.offscreen PROPERTIES LABELS "display" TIMEOUT 60)
endif()

if(CLUSTER_BUILD_TESTS)
  add_executable(screenshot_check tests/screenshot_check.cpp)
  target_link_libraries(screenshot_check PRIVATE Qt6::Gui)
  set_target_properties(screenshot_check PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
  set_target_properties(cluster-display PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endif()
