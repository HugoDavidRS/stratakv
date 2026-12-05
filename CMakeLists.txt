cmake_minimum_required(VERSION 3.25)
project(stratakv VERSION 0.4.0 DESCRIPTION "Motor clave-valor con árbol LSM" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Tipo de compilación" FORCE)
endif()

option(STRATAKV_BUILD_TESTS "Compilar las pruebas" ON)
option(STRATAKV_BUILD_TOOLS "Compilar servidor, cliente y benchmark" ON)
option(STRATAKV_WERROR "Tratar las advertencias como errores" OFF)
set(STRATAKV_SANITIZE "" CACHE STRING "Sanitizadores: address;undefined o thread")

add_library(stratakv_warnings INTERFACE)
if(MSVC)
  target_compile_options(stratakv_warnings INTERFACE /W4 /permissive- /utf-8 /Zc:__cplusplus
                                                     /wd4324)
  target_compile_definitions(stratakv_warnings INTERFACE _CRT_SECURE_NO_WARNINGS)
  if(STRATAKV_WERROR)
    target_compile_options(stratakv_warnings INTERFACE /WX)
  endif()
else()
  target_compile_options(stratakv_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow
                                                     -Wconversion -Wsign-conversion -Wnon-virtual-dtor)
  if(STRATAKV_WERROR)
    target_compile_options(stratakv_warnings INTERFACE -Werror)
  endif()
endif()

if(STRATAKV_SANITIZE AND NOT MSVC)
  string(REPLACE ";" "," _san "${STRATAKV_SANITIZE}")
  add_compile_options(-fsanitize=${_san} -fno-omit-frame-pointer -fno-sanitize-recover=all)
  add_link_options(-fsanitize=${_san})
endif()

find_package(Threads REQUIRED)

add_subdirectory(src)

if(STRATAKV_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

if(STRATAKV_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
