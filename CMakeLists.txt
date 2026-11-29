cmake_minimum_required(VERSION 3.24)
project(Sand2D
    VERSION 1.0.0
    LANGUAGES C CXX
)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(SANDBOX_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(SANDBOX_ENABLE_ASAN "Enable AddressSanitizer" OFF)

# Platform-specific settings
if(WIN32)
    add_compile_definitions(_UNICODE UNICODE)
    # MSVC-specific warnings
    if(MSVC)
        add_compile_options(/W4)
        if(SANDBOX_WARNINGS_AS_ERRORS)
            add_compile_options(/WX)
        endif()
    else()
        # MinGW/Clang on Windows
        add_compile_options(-Wall -Wextra)
        if(SANDBOX_WARNINGS_AS_ERRORS)
            add_compile_options(-Werror)
        endif()
    endif()
elseif(UNIX AND NOT APPLE)
    # Linux
    add_compile_options(-Wall -Wextra)
    if(SANDBOX_WARNINGS_AS_ERRORS)
        add_compile_options(-Werror)
    endif()

    # AddressSanitizer for Linux
    if(SANDBOX_ENABLE_ASAN)
        add_compile_options(-fsanitize=address)
        add_link_options(-fsanitize=address)
    endif()
endif()

add_subdirectory(src)

if(EXISTS "${CMAKE_BINARY_DIR}/compile_commands.json")
    configure_file(
        "${CMAKE_BINARY_DIR}/compile_commands.json"
        "${CMAKE_SOURCE_DIR}/compile_commands.json"
        COPYONLY
    )
endif()
