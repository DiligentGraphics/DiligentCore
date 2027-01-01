cmake_minimum_required (VERSION 3.10)

project(Diligent-EmscriptenPlatform CXX)

set(INTERFACE
    interface/EmscriptenBrowserObject.hpp
    interface/EmscriptenDebug.hpp
    interface/EmscriptenFileSystemLocation.hpp
    interface/EmscriptenFileSystem.hpp
    interface/EmscriptenPlatformDefinitions.h
    interface/EmscriptenPlatformMisc.hpp
    interface/EmscriptenNativeWindow.h
    ../Linux/interface/LinuxPlatformMisc.hpp
)

set(EMSCRIPTEN_BROWSER_OBJECTS_JS src/EmscriptenBrowserObjects.js)

set(SOURCE
    ${EMSCRIPTEN_BROWSER_OBJECTS_JS}
    src/EmscriptenBrowserObject.cpp
    src/EmscriptenDebug.cpp
    src/EmscriptenFileDialog.cpp
    src/EmscriptenDirectoryIterator.cpp
    src/EmscriptenFileSystemLocation.cpp
    src/EmscriptenFileSystem.cpp
    src/EmscriptenPlatformMisc.cpp
    ../Linux/src/LinuxFileSystem.cpp
    ../Linux/src/LinuxDirectoryIterator.cpp
)

set_source_files_properties(${EMSCRIPTEN_BROWSER_OBJECTS_JS} PROPERTIES HEADER_FILE_ONLY TRUE)

add_library(Diligent-EmscriptenPlatform ${SOURCE} ${INTERFACE} ${PLATFORM_INTERFACE_HEADERS})
set_common_target_properties(Diligent-EmscriptenPlatform)

target_include_directories(Diligent-EmscriptenPlatform
PUBLIC
    interface
)

target_link_libraries(Diligent-EmscriptenPlatform
PRIVATE
    Diligent-BuildSettings
PUBLIC
    Diligent-BasicPlatform
    Diligent-PlatformInterface
    Diligent-PublicBuildSettings
)

target_link_options(Diligent-EmscriptenPlatform PUBLIC
    -sJSPI=1
)

target_link_options(Diligent-EmscriptenPlatform PUBLIC
    "$<BUILD_INTERFACE:SHELL:--js-library \"${CMAKE_CURRENT_SOURCE_DIR}/${EMSCRIPTEN_BROWSER_OBJECTS_JS}\">"
)
set(EMSCRIPTEN_BROWSER_OBJECTS_LINK_DEPENDS
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/${EMSCRIPTEN_BROWSER_OBJECTS_JS}>"
)

source_group("src" FILES ${SOURCE})
source_group("interface\\emscripten" FILES ${INTERFACE})
source_group("interface\\common" FILES ${PLATFORM_INTERFACE_HEADERS})

if(DILIGENT_INSTALL_CORE)
    get_target_relative_dir(Diligent-EmscriptenPlatform EMSCRIPTEN_PLATFORM_DIR) # DiligentCore/Platforms/Emscripten
    cmake_path(GET EMSCRIPTEN_PLATFORM_DIR PARENT_PATH PLATFORMS_DIR)            # DiligentCore/Platforms

    target_link_options(Diligent-EmscriptenPlatform PUBLIC
        "$<INSTALL_INTERFACE:SHELL:--js-library \"$<INSTALL_PREFIX>/${CMAKE_INSTALL_INCLUDEDIR}/${EMSCRIPTEN_PLATFORM_DIR}/${EMSCRIPTEN_BROWSER_OBJECTS_JS}\">"
    )
    list(APPEND EMSCRIPTEN_BROWSER_OBJECTS_LINK_DEPENDS
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/${EMSCRIPTEN_PLATFORM_DIR}/${EMSCRIPTEN_BROWSER_OBJECTS_JS}>"
    )
    install(FILES ${EMSCRIPTEN_BROWSER_OBJECTS_JS}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${EMSCRIPTEN_PLATFORM_DIR}/src")
    install_core_lib(Diligent-EmscriptenPlatform)

    install(
        DIRECTORY   "../Linux/interface"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${PLATFORMS_DIR}/Linux"
    )
endif()

set_target_properties(Diligent-EmscriptenPlatform PROPERTIES
    FOLDER DiligentCore/Platforms
    INTERFACE_LINK_DEPENDS "${EMSCRIPTEN_BROWSER_OBJECTS_LINK_DEPENDS}"
)
