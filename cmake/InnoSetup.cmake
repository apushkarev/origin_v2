# Optional, explicit bootstrap for build machines without Inno Setup 7.
cmake_minimum_required(VERSION 3.22)
if(NOT WIN32)
    message(FATAL_ERROR "Run this script on the Windows build machine")
endif()
set(deps "${CMAKE_CURRENT_SOURCE_DIR}/build/deps")
if(EXISTS "${deps}/inno/ISCC.exe")
    message(STATUS "Using the existing compiler in ${deps}/inno")
    return()
endif()
set(exe "${deps}/downloads/innosetup-7.1.1-x64.exe")
file(DOWNLOAD "https://github.com/jrsoftware/issrc/releases/download/is-7_1_1/innosetup-7.1.1-x64.exe"
     "${exe}" TLS_VERIFY ON
     EXPECTED_HASH SHA256=8a5a6711c3766a6e5fb74f280ba0e3551e719ce94538d901fdbd1f8f9920b3f0)
file(TO_NATIVE_PATH "${deps}/inno" folder)
execute_process(COMMAND "${exe}" /PORTABLE=1 /CURRENTUSER /VERYSILENT /SP- /SUPPRESSMSGBOXES
                /NORESTART /NOICONS "/DIR=${folder}" COMMAND_ERROR_IS_FATAL ANY)
if(NOT EXISTS "${deps}/inno/ISCC.exe")
    message(FATAL_ERROR "Portable Inno Setup compiler was not created")
endif()
