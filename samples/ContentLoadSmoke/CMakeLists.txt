add_executable(PhotinoX.Cpp.ContentLoadSmoke)

target_sources(
    PhotinoX.Cpp.ContentLoadSmoke
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.ContentLoadSmoke
    PRIVATE
        PhotinoX::Cpp
)

if(WIN32)
    target_link_libraries(
        PhotinoX.Cpp.ContentLoadSmoke
        PRIVATE
            ws2_32
    )
endif()

photinox_copy_native_runtime(PhotinoX.Cpp.ContentLoadSmoke)
