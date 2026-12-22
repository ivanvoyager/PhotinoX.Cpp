add_executable(PhotinoX.Cpp.NavigationHistorySmoke)

target_sources(
    PhotinoX.Cpp.NavigationHistorySmoke
    PRIVATE
        main.cpp
)

target_link_libraries(
    PhotinoX.Cpp.NavigationHistorySmoke
    PRIVATE
        PhotinoX::Cpp
)

if(WIN32)
    target_link_libraries(
        PhotinoX.Cpp.NavigationHistorySmoke
        PRIVATE
            ws2_32
    )
endif()

photinox_copy_native_runtime(PhotinoX.Cpp.NavigationHistorySmoke)
