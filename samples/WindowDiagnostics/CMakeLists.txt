add_executable(PhotinoX.Cpp.WindowDiagnostics)

target_sources(
    PhotinoX.Cpp.WindowDiagnostics
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.WindowDiagnostics
    PRIVATE
        PhotinoX::Cpp
        nlohmann_json::nlohmann_json
)

photinox_copy_native_runtime(
    PhotinoX.Cpp.WindowDiagnostics
)

add_custom_command(
    TARGET PhotinoX.Cpp.WindowDiagnostics
    POST_BUILD
    COMMAND
        ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/wwwroot"
        "$<TARGET_FILE_DIR:PhotinoX.Cpp.WindowDiagnostics>/wwwroot"
)