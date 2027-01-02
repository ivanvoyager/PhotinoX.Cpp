cmake_minimum_required(VERSION 3.25)

project(
    PhotinoX.Cpp
    VERSION 5.12.0
    LANGUAGES CXX
)

if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(
        FATAL_ERROR
        "PhotinoX.Cpp does not support 32-bit Windows targets. Configure the project for x64 or ARM64."
    )
endif()

include(cmake/PhotinoXNative.cmake)

include(FetchContent)

FetchContent_Declare(
    eventpp
    GIT_REPOSITORY https://github.com/wqking/eventpp.git
    GIT_TAG 1224dd6c9bd4577d686ac42334fc545997f5ece1
)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG e6074a6306c77dae93d00bd6c4ec07d6aae54309
)

FetchContent_MakeAvailable(eventpp nlohmann_json)

add_library(PhotinoX.Cpp STATIC)

add_library(PhotinoX::Cpp ALIAS PhotinoX.Cpp)

target_sources(
    PhotinoX.Cpp
    PRIVATE
        src/native/library.cpp
        src/apartment.internal.cpp
        src/application.cpp
        src/dispatcher.cpp
        src/event_token.cpp
        src/menu.cpp
        src/menu.internal.cpp
        src/platform_paths.cpp
        src/script_exception.cpp
        src/window.cpp
        src/window_collection.cpp
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS include
        FILES
            include/photinox/application.hpp
            include/photinox/callbacks.hpp
            include/photinox/dialogs.hpp
            include/photinox/dispatcher.hpp
            include/photinox/enums.hpp
            include/photinox/event_args.hpp
            include/photinox/event_token.hpp
            include/photinox/geometry.hpp
            include/photinox/menu.hpp
            include/photinox/photinox.hpp
            include/photinox/platform.hpp
            include/photinox/runtime_info.hpp
            include/photinox/script_exception.hpp
            include/photinox/window.hpp
            include/photinox/window_collection.hpp
)

target_include_directories(
    PhotinoX.Cpp
    PRIVATE
        src
)

target_compile_features(
    PhotinoX.Cpp
    PUBLIC
        cxx_std_20
)

set_target_properties(
    PhotinoX.Cpp
    PROPERTIES
        CXX_EXTENSIONS OFF
)

if(CMAKE_DL_LIBS)
    target_link_libraries(
        PhotinoX.Cpp
        PRIVATE
            ${CMAKE_DL_LIBS}
    )
endif()

target_link_libraries(
    PhotinoX.Cpp
    PRIVATE
        eventpp::eventpp
        nlohmann_json::nlohmann_json
)

if(WIN32)
    target_link_libraries(
        PhotinoX.Cpp
        PRIVATE
            Ole32
            Shell32
    )
endif()

if(MSVC)
    target_compile_options(
        PhotinoX.Cpp
        PRIVATE
            /W4
            /permissive-
            /utf-8
    )
else()
    target_compile_options(
        PhotinoX.Cpp
        PRIVATE
            -Wall
            -Wextra
            -Wpedantic
    )
endif()

option(
    PHOTINOX_BUILD_SAMPLES
    "Build PhotinoX.Cpp samples"
    ${PROJECT_IS_TOP_LEVEL}
)

if(PHOTINOX_BUILD_SAMPLES)
    add_subdirectory(samples/ChromelessDragResizeDemo)
    add_subdirectory(samples/ChromelessMenuDemo)
    add_subdirectory(samples/ContentLoadSmoke)
    add_subdirectory(samples/CustomSchemes)
    add_subdirectory(samples/DialogsDemo)
    add_subdirectory(samples/ExecuteScriptDemo)
    add_subdirectory(samples/ExecuteScriptSmoke)
    add_subdirectory(samples/HelloWorld)
    add_subdirectory(samples/MenuDemo)
    add_subdirectory(samples/NavigationHistorySmoke)
    add_subdirectory(samples/NavigationPolicyDemo)
    add_subdirectory(samples/NotificationDiagnostics)
    add_subdirectory(samples/RuntimeDiagnostics)
    add_subdirectory(samples/SplashScreen)
    add_subdirectory(samples/TransparencyDemo)
    add_subdirectory(samples/WindowDiagnostics)
endif()