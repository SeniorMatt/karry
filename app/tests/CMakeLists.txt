find_package(Qt6 REQUIRED COMPONENTS Test)
set(KARRY_CLI_BIN "${CMAKE_SOURCE_DIR}/target/release/karry-cli" CACHE FILEPATH "karry-cli the GUI tests drive")
foreach(t window confirm shots tree)
    add_executable(tst_${t} tst_${t}.cpp)
    target_compile_definitions(tst_${t} PRIVATE
        KARRY_CLI_BIN="${KARRY_CLI_BIN}"
        KARRY_SEED="${CMAKE_SOURCE_DIR}/tests/seed-home.sh")
    target_link_libraries(tst_${t} PRIVATE karry-ui Qt6::Test)
    add_test(NAME ${t} COMMAND tst_${t})
    set_tests_properties(${t} PROPERTIES TIMEOUT 600
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;ASAN_OPTIONS=detect_leaks=0:abort_on_error=0;UBSAN_OPTIONS=print_stacktrace=1")
endforeach()
