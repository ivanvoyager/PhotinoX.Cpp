add_executable(PhotinoX.Cpp.ChromelessMenuDemo)

target_sources(
    PhotinoX.Cpp.ChromelessMenuDemo
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.ChromelessMenuDemo
    PRIVATE
        PhotinoX::Cpp
        nlohmann_json::nlohmann_json
)

photinox_copy_native_runtime(PhotinoX.Cpp.ChromelessMenuDemo)

add_custom_command(
    TARGET PhotinoX.Cpp.ChromelessMenuDemo
    POST_BUILD
    COMMAND
        ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/wwwroot"
        "$<TARGET_FILE_DIR:PhotinoX.Cpp.ChromelessMenuDemo>/wwwroot"
)
