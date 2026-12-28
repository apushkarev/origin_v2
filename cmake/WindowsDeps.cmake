# Dependency cache local to this source snapshot. Called by tools/build_windows.cmd.
cmake_minimum_required(VERSION 3.22)
set(deps "${CMAKE_CURRENT_SOURCE_DIR}/build/deps")
set(vcpkg "${deps}/vcpkg")
set(revision 66627352a6f9913c1e29d5776c1df82d8730e824)
file(MAKE_DIRECTORY "${deps}/downloads")
if(NOT EXISTS "${vcpkg}/.git")
    execute_process(COMMAND git init "${vcpkg}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git -C "${vcpkg}" fetch --depth=1 https://github.com/microsoft/vcpkg.git "${revision}"
                    COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND git -C "${vcpkg}" checkout --detach FETCH_HEAD COMMAND_ERROR_IS_FATAL ANY)
endif()
execute_process(COMMAND git -C "${vcpkg}" rev-parse HEAD OUTPUT_VARIABLE commit
                OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
if(NOT commit STREQUAL revision)
    message(FATAL_ERROR "Expected vcpkg at ${revision} in ${vcpkg}. Choose a fresh build folder.")
endif()
if(NOT EXISTS "${vcpkg}/vcpkg.exe")
    execute_process(COMMAND cmd /d /c bootstrap-vcpkg.bat -disableMetrics
                    WORKING_DIRECTORY "${vcpkg}" COMMAND_ERROR_IS_FATAL ANY)
endif()
execute_process(COMMAND "${vcpkg}/vcpkg.exe" install zlib "libjpeg-turbo[turbojpeg]" "libavif[aom]" libjxl
                --triplet=x64-windows WORKING_DIRECTORY "${vcpkg}" COMMAND_ERROR_IS_FATAL ANY)

# The LP64 distribution includes LAPACK and an MSVC import library.
set(release "https://github.com/OpenMathLib/OpenBLAS/releases/download/v0.3.34")
set(zip "${deps}/downloads/OpenBLAS-0.3.34-x64.zip")
file(DOWNLOAD "${release}/OpenBLAS-0.3.34-x64.zip" "${zip}" TLS_VERIFY ON
     EXPECTED_HASH SHA256=e9cb6134541f36c27346d5fc5995652f060fba227cebbbabcbda5a5a44d7c76b)
if(NOT EXISTS "${deps}/openblas/bin/libopenblas.dll")
    file(ARCHIVE_EXTRACT INPUT "${zip}" DESTINATION "${deps}/openblas")
endif()
file(DOWNLOAD "https://raw.githubusercontent.com/OpenMathLib/OpenBLAS/v0.3.34/LICENSE"
     "${deps}/openblas/LICENSE" TLS_VERIFY ON
     EXPECTED_HASH SHA256=190b5a9c8d9723fe958ad33916bd7346d96fab3c5ea90832bb02d854f620fcff)
file(DOWNLOAD "https://raw.githubusercontent.com/qt/qtbase/v6.11.1/LICENSES/LGPL-3.0-only.txt"
     "${deps}/Qt-LGPL.txt" TLS_VERIFY ON
     EXPECTED_HASH SHA256=da7eabb7bafdf7d3ae5e9f223aa5bdc1eece45ac569dc21b3b037520b4464768)
