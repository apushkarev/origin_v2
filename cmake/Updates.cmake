option(ORIGIN_UPDATES "Enable signed updates in installed builds" OFF)
if(NOT ORIGIN_UPDATES)
    return()
endif()
set(key_file "${CMAKE_CURRENT_SOURCE_DIR}/config/update-key.pub")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${key_file}")
file(READ "${key_file}" update_key)
string(STRIP "${update_key}" update_key)
string(LENGTH "${update_key}" key_length)
if(NOT key_length EQUAL 44 OR NOT update_key MATCHES "^[a-zA-Z0-9+/]+=$")
    message(FATAL_ERROR "Expected a base64 Ed25519 public key in config/update-key.pub")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/UpdateSDK.cmake")
set(feeds "https://github.com/apushkarev/origin_v2/releases/latest/download")
target_compile_definitions(origin PRIVATE ORIGIN_UPDATES=1)
if(APPLE)
    set(ORIGIN_UPDATE_PLIST "
    <key>SUFeedURL</key><string>${feeds}/macos.xml</string>
    <key>SUPublicEDKey</key><string>${update_key}</string>
    <key>SUVerifyUpdateBeforeExtraction</key><true/>
    <key>SURequireSignedFeed</key><true/>
    <key>SURequireFeedBundleIdentifier</key><true/>
    <key>SUScheduledCheckInterval</key><integer>86400</integer>
    <key>SUAllowsAutomaticUpdates</key><false/>
    <key>SUEnableSystemProfiling</key><false/>")
    target_sources(origin PRIVATE src/updates.mm)
    set_property(TARGET origin PROPERTY OBJCXX_STANDARD 20)
    set_source_files_properties(src/updates.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    get_filename_component(sdk "${update_sdk}" ABSOLUTE)
    target_compile_options(origin PRIVATE "-F${sdk}")
    target_link_options(origin PRIVATE "-F${sdk}" "SHELL:-framework Sparkle")
    set_property(TARGET origin APPEND PROPERTY BUILD_RPATH "@executable_path/../Frameworks")
    add_custom_command(TARGET origin POST_BUILD
        COMMAND /usr/bin/ditto "${sdk}/Sparkle.framework" "$<TARGET_BUNDLE_CONTENT_DIR:origin>/Frameworks/Sparkle.framework"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${sdk}/LICENSE"
            "$<TARGET_BUNDLE_CONTENT_DIR:origin>/Resources/Sparkle-LICENSE.txt"
        VERBATIM)
else()
    target_sources(origin PRIVATE src/updates_win.cpp)
    target_compile_definitions(origin PRIVATE ORIGIN_UPDATE_KEY="${update_key}" ORIGIN_UPDATE_FEED="${feeds}/windows.xml")
    target_include_directories(origin PRIVATE "${update_sdk}/include")
    target_link_libraries(origin PRIVATE "${update_sdk}/x64/Release/WinSparkle.lib" version)
    add_custom_command(TARGET origin POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${update_sdk}/x64/Release/WinSparkle.dll" "$<TARGET_FILE_DIR:origin>"
        VERBATIM)
endif()
