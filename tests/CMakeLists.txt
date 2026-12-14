add_executable(poker_common_tests
    common/common_tests.cpp)

target_link_libraries(poker_common_tests
    PRIVATE
        poker_common
        GTest::gtest_main
        poker_warnings)

add_test(NAME poker_common_tests COMMAND poker_common_tests)

add_executable(poker_core_tests
    core/core_tests.cpp
    core/engine_tests.cpp
    core/settlement_tests.cpp)

target_link_libraries(poker_core_tests
    PRIVATE
        poker_core
        GTest::gtest_main
        poker_warnings)

add_test(NAME poker_core_tests COMMAND poker_core_tests)

add_executable(poker_table_tests table/table_tests.cpp)
target_link_libraries(poker_table_tests PRIVATE poker_table GTest::gtest_main poker_warnings)
add_test(NAME poker_table_tests COMMAND poker_table_tests)

add_executable(poker_net_tests net/frame_tests.cpp net/server_tests.cpp)
target_link_libraries(poker_net_tests PRIVATE poker_net poker_server poker_view GTest::gtest_main poker_warnings)
add_test(NAME poker_net_tests COMMAND poker_net_tests)

if(TARGET poker_sim)
    add_test(NAME poker_sim_smoke COMMAND poker_sim 100 20261214)
    find_package(Python3 3.8 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME poker_loopback COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/net/integration.py
            $<TARGET_FILE:poker_svr> $<TARGET_FILE:conn_svr>
            $<TARGET_FILE:client_svr> $<TARGET_FILE:poker_sim>)
        set_tests_properties(poker_loopback PROPERTIES TIMEOUT 30)
    endif()
endif()

if(WIN32 AND EXISTS "C:/msys64/mingw64/bin")
    get_property(poker_tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${poker_tests} PROPERTIES
        ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:C:/msys64/mingw64/bin")
endif()
