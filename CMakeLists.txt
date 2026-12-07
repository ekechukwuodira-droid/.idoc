cmake_minimum_required(VERSION 3.20)
project(iDoc VERSION 1.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(IDOC_SANITIZE "Build iDoc with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(IDOC_BUILD_FUZZERS "Build libFuzzer harnesses (requires clang); implies IDOC_SANITIZE" OFF)
if(IDOC_BUILD_FUZZERS)
  set(IDOC_SANITIZE ON)
endif()
if(IDOC_SANITIZE)
  if(MSVC)
    message(FATAL_ERROR "IDOC_SANITIZE uses GCC/Clang sanitizer flags and is not supported with MSVC")
  endif()
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  add_link_options(-fsanitize=address,undefined)
endif()

if(NOT ZSTD_INCLUDE_DIR)
  find_path(ZSTD_INCLUDE_DIR NAMES zstd.h REQUIRED)
endif()
if(NOT ZSTD_LIBRARY)
  find_library(ZSTD_LIBRARY NAMES zstd REQUIRED)
endif()

# Helper to define each modular iDoc static library cleanly
function(idoc_add_module target_name alias_name dir_name)
  file(GLOB_RECURSE _srcs CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${dir_name}/src/*.cpp")
  list(FILTER _srcs EXCLUDE REGEX "/tests/")
  add_library(${target_name} STATIC ${_srcs})
  add_library(iDoc::${alias_name} ALIAS ${target_name})
  target_include_directories(${target_name} PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/${dir_name}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
  target_compile_features(${target_name} PUBLIC cxx_std_17)
  if(MSVC)
    target_compile_definitions(${target_name} PRIVATE _CRT_SECURE_NO_WARNINGS)
  endif()
endfunction()

# ===========================================================================
# Modular iDoc Sub-Libraries (independently buildable & testable)
# ===========================================================================
idoc_add_module(iDoc_DocumentModel DocumentModel iDoc.DocumentModel)

idoc_add_module(iDoc_Autocorrect Autocorrect iDoc.Autocorrect)

idoc_add_module(iDoc_Storage Storage iDoc.Storage)
target_include_directories(iDoc_Storage PUBLIC $<BUILD_INTERFACE:${ZSTD_INCLUDE_DIR}>)
target_link_libraries(iDoc_Storage PUBLIC ${ZSTD_LIBRARY})

idoc_add_module(iDoc_Resolution Resolution iDoc.Resolution)
target_link_libraries(iDoc_Resolution PUBLIC iDoc::DocumentModel)

idoc_add_module(iDoc_Typography Typography iDoc.Typography)
target_include_directories(iDoc_Typography PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/iDoc.Layout/include>
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/iDoc.Typography/src/layout>)
target_link_libraries(iDoc_Typography PUBLIC iDoc::DocumentModel iDoc::Resolution)

idoc_add_module(iDoc_Layout Layout iDoc.Layout)
target_link_libraries(iDoc_Layout PUBLIC iDoc::DocumentModel iDoc::Resolution iDoc::Typography)

idoc_add_module(iDoc_Editing Editing iDoc.Editing)
target_link_libraries(iDoc_Editing PUBLIC iDoc::DocumentModel iDoc::Resolution iDoc::Layout)

idoc_add_module(iDoc_Serialization Serialization iDoc.Serialization)
target_link_libraries(iDoc_Serialization PUBLIC iDoc::DocumentModel iDoc::Storage)

idoc_add_module(iDoc_Rendering Rendering iDoc.Rendering)
target_link_libraries(iDoc_Rendering PUBLIC iDoc::DocumentModel iDoc::Layout)

idoc_add_module(iDoc_Publishing Publishing iDoc.Publishing)
target_link_libraries(iDoc_Publishing PUBLIC iDoc::DocumentModel iDoc::Rendering)

# ===========================================================================
# Umbrella iDoc Target (links all 10 modules)
# ===========================================================================
add_library(iDoc INTERFACE)
add_library(iDoc::iDoc ALIAS iDoc)
target_include_directories(iDoc INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/iDoc.CApi/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(iDoc INTERFACE
  iDoc::DocumentModel
  iDoc::Editing
  iDoc::Autocorrect
  iDoc::Resolution
  iDoc::Typography
  iDoc::Layout
  iDoc::Serialization
  iDoc::Storage
  iDoc::Rendering
  iDoc::Publishing
  ${ZSTD_LIBRARY})

# ===========================================================================
# Windows Native C ABI Bridge (iDoc.CApi)
# ===========================================================================
if(WIN32)
  add_library(iDocNativeBridge SHARED iDoc.CApi/idoc_capi.cpp)
  target_compile_definitions(iDocNativeBridge PRIVATE _CRT_SECURE_NO_WARNINGS IDOC_CAPI_EXPORTS)
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../PRIVATE/engines/iMedia/include/imedia/codecs.h")
    target_include_directories(iDocNativeBridge PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../PRIVATE/engines/iMedia/include")
    target_sources(iDocNativeBridge PRIVATE
      ../../PRIVATE/engines/iMedia/src/codecs.cpp
      ../../PRIVATE/engines/iMedia/src/encoders.cpp
      ../../PRIVATE/engines/iMedia/src/orientation.cpp
      ../../PRIVATE/engines/iMedia/src/fileio.cpp
      ../../PRIVATE/engines/iMedia/src/extcodecs.cpp
    )
  endif()
  target_link_libraries(iDocNativeBridge PRIVATE iDoc::iDoc ole32 dwrite ${ZSTD_LIBRARY})
  set_target_properties(iDocNativeBridge PROPERTIES OUTPUT_NAME "iDoc.NativeBridge")
endif()

include(CTest)
if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
  enable_testing()
  add_subdirectory(tests)
  add_test(NAME iDocRegression COMMAND iDocTests)
endif()
if(IDOC_BUILD_FUZZERS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/CMakeLists.txt")
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "IDOC_BUILD_FUZZERS requires a Clang compiler")
  endif()
  add_subdirectory(fuzz)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/ProfessionalSmoke.cpp")
  add_executable(iDocProfessionalSmoke tests/ProfessionalSmoke.cpp)
  target_link_libraries(iDocProfessionalSmoke PRIVATE iDoc::iDoc)
endif()

# Consumer installation
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  include(GNUInstallDirs)
  install(TARGETS
    iDoc
    iDoc_DocumentModel
    iDoc_Editing
    iDoc_Autocorrect
    iDoc_Resolution
    iDoc_Typography
    iDoc_Layout
    iDoc_Serialization
    iDoc_Storage
    iDoc_Rendering
    iDoc_Publishing
    EXPORT iDocTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.CApi/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.DocumentModel/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Editing/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Autocorrect/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Resolution/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Typography/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Layout/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Serialization/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Storage/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Rendering/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(DIRECTORY iDoc.Publishing/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(EXPORT iDocTargets
    FILE iDocTargets.cmake
    NAMESPACE iDoc::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/iDoc)
  install(FILES docs/ARCHITECTURE.md docs/CONSUMING_IDOC.md DESTINATION share/doc/iDoc)
endif()
