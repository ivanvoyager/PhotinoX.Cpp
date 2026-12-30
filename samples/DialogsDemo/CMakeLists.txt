add_executable(PhotinoX.Cpp.DialogsDemo)

target_sources(
    PhotinoX.Cpp.DialogsDemo
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.DialogsDemo
    PRIVATE
        PhotinoX::Cpp
        nlohmann_json::nlohmann_json
)

photinox_copy_native_runtime(PhotinoX.Cpp.DialogsDemo)

add_custom_command(
    TARGET PhotinoX.Cpp.DialogsDemo
    POST_BUILD
    COMMAND
        ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/wwwroot"
        "$<TARGET_FILE_DIR:PhotinoX.Cpp.DialogsDemo>/wwwroot"
)