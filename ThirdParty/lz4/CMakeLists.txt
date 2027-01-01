cmake_minimum_required(VERSION 3.19...3.24)

include(FetchContent)

FetchContent_Declare(
    diligent_lz4
    URL      https://github.com/lz4/lz4/releases/download/v1.12.0/lz4-1.12.0.tar.gz
    URL_HASH SHA256=90da509d3f0e5d4c6457ab1046a32c986a8e0785ab899086df1cffbcc2220954
)
FetchContent_MakeAvailable(diligent_lz4)

# Only use files from lib/, which is licensed under BSD-2-Clause.
# Other directories are generally licensed under GPL-2.0-or-later.
add_library(Diligent-LZ4 STATIC
    "${diligent_lz4_SOURCE_DIR}/lib/lz4.c"
    "${diligent_lz4_SOURCE_DIR}/lib/lz4hc.c"
)
target_include_directories(Diligent-LZ4 PUBLIC "${diligent_lz4_SOURCE_DIR}/lib")

# Let Core's visibility settings apply when linking LZ4 into shared libraries.
target_compile_definitions(Diligent-LZ4 PRIVATE LZ4LIB_VISIBILITY=)
if(DILIGENT_SANITIZER_COMPILE_OPTIONS)
    target_compile_options(Diligent-LZ4 PRIVATE ${DILIGENT_SANITIZER_COMPILE_OPTIONS})
endif()

set_common_target_properties(Diligent-LZ4)
set_targets_emscripten_properties(Diligent-LZ4)

install(FILES "${diligent_lz4_SOURCE_DIR}/lib/LICENSE" DESTINATION "Licenses/ThirdParty/${DILIGENT_CORE_DIR}" RENAME LZ4-License.txt)
