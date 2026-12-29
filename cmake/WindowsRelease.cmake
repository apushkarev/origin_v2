# Invoked by tools/build_windows.cmd after a Release build and CTest.
cmake_minimum_required(VERSION 3.22)
if(NOT WIN32)
    message(FATAL_ERROR "Build the Windows release on Windows")
endif()
find_program(iscc NAMES ISCC.exe HINTS "${CMAKE_CURRENT_SOURCE_DIR}/build/deps/inno"
    "$ENV{LOCALAPPDATA}/Programs/Inno Setup 7" "$ENV{ProgramFiles}/Inno Setup 7")
if(NOT iscc)
    message(FATAL_ERROR "Install Inno Setup 7 or run cmake -P cmake/InnoSetup.cmake first")
endif()
load_cache("${CMAKE_CURRENT_SOURCE_DIR}/build/win64" READ_WITH_PREFIX build_
           CMAKE_PROJECT_VERSION CMAKE_BUILD_TYPE ORIGIN_D3D12 ORIGIN_UPDATES)
if(NOT build_CMAKE_BUILD_TYPE STREQUAL "Release" OR NOT build_ORIGIN_D3D12 OR NOT build_ORIGIN_UPDATES
   OR NOT build_CMAKE_PROJECT_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
    message(FATAL_ERROR "Expected a versioned Release build with Direct3D and updates enabled")
endif()
set(prefix "Origin-${build_CMAKE_PROJECT_VERSION}-windows-x64")
set(out "${CMAKE_CURRENT_SOURCE_DIR}/build/release")
string(RANDOM LENGTH 12 nonce)
set(work "${CMAKE_CURRENT_SOURCE_DIR}/build/package-${nonce}")
set(app "${work}/Origin 2")
include("${CMAKE_CURRENT_LIST_DIR}/WindowsPackage.cmake")

# A development PATH can mask missing DLLs or Qt plugins. Launch the shipped
# executable against only the Windows system directories and its own data.
set(ENV{PATH} "$ENV{SystemRoot}/System32;$ENV{SystemRoot}")
set(ENV{QT_QPA_PLATFORM} "offscreen")
set(ENV{QT_QPA_FONTDIR} "$ENV{SystemRoot}/Fonts")
unset(ENV{QT_PLUGIN_PATH})
unset(ENV{ORIGIN_DATA})
unset(ENV{ORIGIN_TRICHROMATE})
execute_process(COMMAND "${app}/Origin 2.exe" --gallery --snapshot "${work}/gallery.png"
                WORKING_DIRECTORY "${work}" TIMEOUT 60 COMMAND_ERROR_IS_FATAL ANY)

# Use a fresh directory so a previous install, tests or local overrides in out/
# can never enter either package. Both formats ship exactly the same payload.
file(TO_NATIVE_PATH "${app}" payload)
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${prefix}-portable.zip" --format=zip "Origin 2"
                WORKING_DIRECTORY "${work}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${iscc}" --quiet "--output-dir=${work}" "--output-filename=${prefix}-setup"
                "--define=Payload=${payload}" "--define=OriginVersion=${build_CMAKE_PROJECT_VERSION}"
                "${CMAKE_CURRENT_LIST_DIR}/Origin.iss" COMMAND_ERROR_IS_FATAL ANY)
file(MAKE_DIRECTORY "${out}")
foreach(name "${prefix}-portable.zip" "${prefix}-setup.exe")
    file(SHA256 "${work}/${name}" digest)
    file(RENAME "${work}/${name}" "${out}/${name}")
    file(CONFIGURE OUTPUT "${out}/${name}.sha256" CONTENT "${digest}  ${name}\n" NEWLINE_STYLE LF)
    message(STATUS "Created ${out}/${name}")
endforeach()
file(REMOVE_RECURSE "${work}")
