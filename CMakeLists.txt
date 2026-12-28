cmake_minimum_required(VERSION 3.22)
project(Origin VERSION 0.24.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.6 REQUIRED COMPONENTS Widgets Concurrent)
include(CTest)
include(cmake/LibRaw.cmake)

add_library(origin_ui STATIC
    src/fit.cpp src/fit.h src/fit_kernel.h
    src/publish.h src/publish_kernel.h
    src/output.cpp src/output.h src/edits.cpp src/edits.h src/autocurve.cpp src/autocurve.h
    src/scene.cpp src/scene.h src/localtone.cpp src/localtone.h
    src/display.cpp src/display.h src/drt_kernel.h src/preview.h src/raw.cpp src/raw.h src/recovery_kernel.h src/develop.cpp
    src/profile.cpp src/profile.h src/profiling.cpp src/profiling.h
    src/processing.cpp src/processing.h
    src/geometry.cpp src/geometry.h src/geometry_editor.cpp
    src/widgets.cpp src/widgets.h
    src/scopes.cpp src/scopes.h
    src/inspector.cpp src/inspector.h
    src/window.cpp src/window.h src/window_geometry.cpp src/exportdialog.cpp src/exportdialog.h
)
include(cmake/Codecs.cmake)
include(cmake/Trichromate.cmake)
target_include_directories(origin_ui PUBLIC src)
target_link_libraries(origin_ui PUBLIC Qt6::Widgets Qt6::Concurrent PRIVATE origin_libraw)
if(APPLE)
    option(ORIGIN_HDR_OUTPUT "Enable HDR PQ preview and export on macOS" ON)
    if(ORIGIN_HDR_OUTPUT)
        target_compile_definitions(origin_ui PUBLIC ORIGIN_HDR_OUTPUT=1)
    endif()
    set_source_files_properties(src/profiling.cpp PROPERTIES COMPILE_OPTIONS "-fblocks;-fno-math-errno")
    target_link_libraries(origin_ui PRIVATE "-framework Accelerate")
    enable_language(OBJCXX)
    target_sources(origin_ui PRIVATE src/edr.mm src/waveform.mm src/preview.mm src/spatial.mm src/sensor.mm src/openpanel.mm)
    set_source_files_properties(src/edr.mm src/waveform.mm src/preview.mm src/spatial.mm src/sensor.mm src/openpanel.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set_property(TARGET origin_ui PROPERTY OBJCXX_STANDARD 20)
    target_link_libraries(origin_ui PRIVATE "-framework Metal" "-framework Foundation" "-framework AppKit" "-framework QuartzCore" "-framework CoreGraphics")
    qt_add_resources(origin_ui shaders PREFIX "/" BASE . FILES src/hdr_kernel.h src/monitor.metal src/wave_kernel.h src/skin_kernel.h)
    qt_add_resources(origin_ui preview_shaders PREFIX "/" BASE . FILES src/film_kernel.h src/curve_kernel.h src/preview_kernel.h src/fit_kernel.h src/publish_kernel.h src/drt_kernel.h src/camera_kernel.h
        src/spatial_kernel.h src/recovery_kernel.h src/sensor_kernel.h src/analysis_kernel.h src/scope_kernel.h)
else()
    set(BLA_SIZEOF_INTEGER 4)
    find_package(LAPACK REQUIRED)
    find_path(CBLAS_INCLUDE_DIR cblas.h PATH_SUFFIXES openblas REQUIRED)
    target_include_directories(origin_ui PRIVATE "${CBLAS_INCLUDE_DIR}")
    target_link_libraries(origin_ui PRIVATE LAPACK::LAPACK)
endif()
file(GLOB samples CONFIGURE_DEPENDS assets/previews/*.jpg)
file(GLOB_RECURSE notices CONFIGURE_DEPENDS licenses/*)
qt_add_resources(origin_ui notices PREFIX "/" BASE . FILES LICENSE ${notices})
qt_add_resources(origin_ui studio PREFIX "/" BASE assets
    FILES assets/Origin.png assets/lights.json assets/surfaces.f64 assets/surfaces.json assets/settings.json assets/photos.json
          assets/icons.png assets/icons.json assets/style.qss ${samples})

add_executable(origin WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(origin PRIVATE origin_ui)
target_compile_definitions(origin PRIVATE ORIGIN_VERSION="${PROJECT_VERSION}")
if(APPLE)
    set_source_files_properties(assets/Origin.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(origin PRIVATE assets/Origin.icns)
    set_target_properties(origin PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "Origin.icns"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Origin-Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
endif()
set_target_properties(origin PROPERTIES
    OUTPUT_NAME "Origin 2"
    MACOSX_BUNDLE_BUNDLE_NAME "Origin 2"
    MACOSX_BUNDLE_GUI_IDENTIFIER "local.origin.v2"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
)

# Keep the two data libraries out of the executable. A standalone Mac bundle
# carries a factory copy. An adjacent config/data overrides it per library.
if(APPLE)
    set(runtime_data "$<TARGET_BUNDLE_CONTENT_DIR:origin>/Resources/config/data")
else()
    set(runtime_data "$<TARGET_FILE_DIR:origin>/resources/config/data")
endif()
file(GLOB_RECURSE camera_files CONFIGURE_DEPENDS config/data/cameras/*)
set_property(TARGET origin APPEND PROPERTY LINK_DEPENDS
    ${camera_files} "${CMAKE_CURRENT_SOURCE_DIR}/config/data/d3500-reference.json" "${generated}/trichromate/manifest.json")
add_custom_command(TARGET origin POST_BUILD
    # Retire stale precomputed camera packages on incremental builds, too.
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${runtime_data}/capture" "${runtime_data}/cameras"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/config/data/cameras" "${runtime_data}/cameras"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/config/data/d3500-reference.json" "${runtime_data}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${generated}/trichromate" "${runtime_data}/trichromate"
    VERBATIM)
if(BUILD_TESTING)
    # Explicit offline experiments only. Keep source photos and renders out of application resources.
    if(APPLE)
        add_executable(camera_metal_tests tests/test_camera_metal.cpp)
        target_link_libraries(camera_metal_tests PRIVATE origin_ui)
        add_test(NAME camera_metal COMMAND camera_metal_tests)
        set_tests_properties(camera_metal PROPERTIES SKIP_RETURN_CODE 77)
        add_executable(preview_bench EXCLUDE_FROM_ALL research/preview/renderer.cpp)
        target_link_libraries(preview_bench PRIVATE origin_ui)
        add_executable(preview_study EXCLUDE_FROM_ALL research/preview/measure.mm)
        target_link_libraries(preview_study PRIVATE origin_ui "-framework Metal" "-framework Foundation" "-framework AppKit")
        target_compile_options(preview_study PRIVATE -fobjc-arc)
        set_property(TARGET preview_study PROPERTY OBJCXX_STANDARD 20)
        target_compile_definitions(preview_study PRIVATE MASKS_FILE="${CMAKE_CURRENT_SOURCE_DIR}/research/preview/masks.metal")
    endif()
    add_executable(tone_study EXCLUDE_FROM_ALL research/shadows/study.cpp)
    target_link_libraries(tone_study PRIVATE origin_ui)
    add_executable(profiling_tests tests/test_profiling.cpp)
    target_link_libraries(profiling_tests PRIVATE origin_ui)
    target_compile_definitions(profiling_tests PRIVATE TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    add_test(NAME spectral_profiling COMMAND profiling_tests)
    add_executable(raw_tests tests/test_raw.cpp)
    target_link_libraries(raw_tests PRIVATE origin_ui)
    target_compile_definitions(raw_tests PRIVATE TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    add_test(NAME camera_color COMMAND raw_tests)
    add_executable(tone_tests tests/test_localtone.cpp)
    target_link_libraries(tone_tests PRIVATE origin_ui)
    add_test(NAME local_tone COMMAND tone_tests)
    add_executable(export_tests tests/test_export.cpp)
    target_link_libraries(export_tests PRIVATE origin_ui)
    # Check the exported codestreams independently of the sidecar metadata.
    foreach(codec IN ITEMS JXL AVIF)
        string(TOLOWER "${codec}" key)
        if(have_${key})
            target_compile_definitions(export_tests PRIVATE ORIGIN_HAS_${codec}=1)
            if(TARGET PkgConfig::${codec})
                target_link_libraries(export_tests PRIVATE PkgConfig::${codec})
            elseif(codec STREQUAL "JXL")
                target_include_directories(export_tests PRIVATE "${ORIGIN_CODEC_DIR}/include")
            else()
                target_include_directories(export_tests PRIVATE "${ORIGIN_AVIF_DIR}/include")
            endif()
        endif()
    endforeach()
    add_test(NAME full_export COMMAND export_tests)
    add_executable(film_tests tests/test_film.cpp)
    target_include_directories(film_tests PRIVATE "${ofx}")
    target_link_libraries(film_tests PRIVATE origin_ui)
    add_test(NAME film_pipeline COMMAND film_tests)
    add_executable(preview_tests tests/test_preview.cpp)
    target_include_directories(preview_tests PRIVATE "${ofx}")
    target_link_libraries(preview_tests PRIVATE origin_ui)
    add_test(NAME preview_and_auto COMMAND preview_tests)
    set(ORIGIN_OS1_DIR "" CACHE PATH "Optional Stylus 1 chart folder with ORF and Adobe and DxO DNGs")
    if(ORIGIN_OS1_DIR)
        add_test(NAME stylus COMMAND raw_tests --stylus "${ORIGIN_OS1_DIR}")
    endif()
    set(ORIGIN_D3500_DIR "" CACHE PATH "Optional DSC_9435 session src folder for RAW tests")
    if(ORIGIN_D3500_DIR)
        add_test(NAME d3500 COMMAND raw_tests "${ORIGIN_D3500_DIR}/dng/DSC_9435.dng" "${ORIGIN_D3500_DIR}/nef/DSC_9435.NEF")
    endif()
    find_package(Qt6 6.6 REQUIRED COMPONENTS Test)
    add_executable(origin_tests tests/test_window.cpp)
    target_link_libraries(origin_tests PRIVATE origin_ui Qt6::Test)
    add_test(NAME native_ui COMMAND origin_tests)
    set_tests_properties(native_ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(ORIGIN_OS1_DIR)
        set_property(TEST native_ui APPEND PROPERTY ENVIRONMENT "ORIGIN_OS1_TEST=${ORIGIN_OS1_DIR}")
    endif()
    set(ORIGIN_NIKON_DIR "" CACHE PATH "Optional NEF sample root with ND3400 and ND5600 folders")
    if(ORIGIN_NIKON_DIR)
        add_test(NAME nikon_samples COMMAND raw_tests --nikon-samples "${ORIGIN_NIKON_DIR}")
    endif()
    set(ORIGIN_CANON_DIR "" CACHE PATH "Optional sample root with CR5II and CR6II CR3 and _ldng pairs")
    if(ORIGIN_CANON_DIR)
        add_test(NAME canon_pairs COMMAND raw_tests --canon-pairs "${ORIGIN_CANON_DIR}")
        set_tests_properties(canon_pairs PROPERTIES TIMEOUT 360)
    endif()
    set(ORIGIN_OLYMPUS_FOLDER "" CACHE PATH "Optional folder of Stylus 1 ORFs with matching _ldng files")
    if(ORIGIN_OLYMPUS_FOLDER)
        set_property(TEST native_ui APPEND PROPERTY ENVIRONMENT "ORIGIN_OLYMPUS_FOLDER=${ORIGIN_OLYMPUS_FOLDER}")
        add_test(NAME olympus_pairs COMMAND raw_tests --olympus-pairs "${ORIGIN_OLYMPUS_FOLDER}")
        set_tests_properties(olympus_pairs PROPERTIES TIMEOUT 600)
    endif()
    set(ORIGIN_XZ2_DIR "" CACHE PATH "Optional XZ-2 studio source with paired orf and dng directories")
    if(ORIGIN_XZ2_DIR)
        add_test(NAME xz2_studio COMMAND raw_tests --xz2 "${ORIGIN_XZ2_DIR}")
    endif()
    set(ORIGIN_XZ2_TEST "" CACHE FILEPATH "Optional Olympus XZ-2 ORF")
    if(ORIGIN_XZ2_TEST)
        set_property(TEST native_ui APPEND PROPERTY ENVIRONMENT "ORIGIN_XZ2_TEST=${ORIGIN_XZ2_TEST}")
    endif()
    set(ORIGIN_TEST_FOLDER "" CACHE PATH "Optional D3500 NEF folder with _ldng exports")
    if(ORIGIN_TEST_FOLDER)
        set_property(TEST native_ui APPEND PROPERTY ENVIRONMENT "ORIGIN_TEST_FOLDER=${ORIGIN_TEST_FOLDER}")
        add_test(NAME linear_dng COMMAND raw_tests --linear "${ORIGIN_TEST_FOLDER}/_ldng")
    endif()
    if(ORIGIN_D3500_DIR)
        set_property(TEST native_ui APPEND PROPERTY ENVIRONMENT "ORIGIN_D3500_TEST=${ORIGIN_D3500_DIR}/dng/DSC_9435.dng")
    endif()
    get_property(test_names DIRECTORY PROPERTY TESTS)
    set_property(TEST ${test_names} APPEND PROPERTY ENVIRONMENT
        "ORIGIN_DATA=${CMAKE_CURRENT_SOURCE_DIR}/config/data" "ORIGIN_TRICHROMATE=${generated}/trichromate")
endif()
