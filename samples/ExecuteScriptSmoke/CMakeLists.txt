add_executable(PhotinoX.Cpp.ExecuteScriptSmoke)

target_sources(
    PhotinoX.Cpp.ExecuteScriptSmoke
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.ExecuteScriptSmoke
    PRIVATE
        PhotinoX::Cpp
        nlohmann_json::nlohmann_json
)

photinox_copy_native_runtime(PhotinoX.Cpp.ExecuteScriptSmoke)
