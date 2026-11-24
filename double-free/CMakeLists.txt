cmake_minimum_required(VERSION 3.20)
project(double_free CXX)

# Override the LLVM version with: cmake -DLLVM_MAJOR=18 ..
set(LLVM_MAJOR 19 CACHE STRING "LLVM major version")
find_package(LLVM REQUIRED CONFIG
             HINTS /usr/lib/llvm-${LLVM_MAJOR}/lib/cmake/llvm)
if(NOT LLVM_VERSION_MAJOR EQUAL LLVM_MAJOR)
  message(FATAL_ERROR "Found LLVM ${LLVM_PACKAGE_VERSION}, expected ${LLVM_MAJOR}")
endif()
message(STATUS "Using LLVM ${LLVM_PACKAGE_VERSION} from ${LLVM_DIR}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(double-free src/main.cpp)
target_include_directories(double-free SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
separate_arguments(LLVM_DEFS NATIVE_COMMAND ${LLVM_DEFINITIONS})
target_compile_definitions(double-free PRIVATE ${LLVM_DEFS})
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(double-free PRIVATE -fno-rtti)
endif()

if(LLVM_LINK_LLVM_DYLIB)
  set(LLVM_LIBS LLVM)
else()
  llvm_map_components_to_libnames(LLVM_LIBS core irreader support)
endif()
target_link_libraries(double-free PRIVATE ${LLVM_LIBS})
