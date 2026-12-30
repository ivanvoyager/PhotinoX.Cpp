add_executable(PhotinoX.Cpp.ExecuteScriptDemo)

target_sources(
    PhotinoX.Cpp.ExecuteScriptDemo
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.ExecuteScriptDemo
    PRIVATE
        PhotinoX::Cpp
        nlohmann_json::nlohmann_json
)

photinox_copy_native_runtime(PhotinoX.Cpp.ExecuteScriptDemo)

add_custom_command(
    TARGET PhotinoX.Cpp.ExecuteScriptDemo
    POST_BUILD
    COMMAND
        ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/wwwroot"
        "$<TARGET_FILE_DIR:PhotinoX.Cpp.ExecuteScriptDemo>/wwwroot"
)
