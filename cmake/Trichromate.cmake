# Use the Trichromate renderer with the Origin print highlight stage.
set(ORIGIN_FILM_BUNDLE "" CACHE PATH "Prepacked film library, kernels and OFX renderer")
if(ORIGIN_FILM_BUNDLE)
    file(READ "${ORIGIN_FILM_BUNDLE}/trichromate/manifest.json" catalog)
    string(JSON format GET "${catalog}" version)
    if(NOT format EQUAL 5)
        message(FATAL_ERROR "Repack the film bundle with Origin 0.28 or later for print highlight support")
    endif()
    set(ofx "${ORIGIN_FILM_BUNDLE}")
    set(generated "${ORIGIN_FILM_BUNDLE}")
    foreach(input look.cpp look.h shader_types.h pixel_kernel.inc film_matrices.inc trichromate/manifest.json)
        if(NOT EXISTS "${generated}/${input}")
            message(FATAL_ERROR "Missing ${input} in ORIGIN_FILM_BUNDLE")
        endif()
    endforeach()
else()
    set(TRICHROMATE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../trichromate_dev_v2" CACHE PATH "Trichromate v2 project")
    set(TRICHROMATE_PYTHON "${TRICHROMATE_ROOT}/venv/bin/python" CACHE FILEPATH "Trichromate build interpreter")
    set(ofx "${TRICHROMATE_ROOT}/native/ofx")
    set(generated "${CMAKE_CURRENT_BINARY_DIR}/film")
    file(GLOB_RECURSE film_sources CONFIGURE_DEPENDS
        "${TRICHROMATE_ROOT}/src/trichromate/*.py"
        "${TRICHROMATE_ROOT}/configs/*.toml" "${TRICHROMATE_ROOT}/configs/*.cube"
        "${TRICHROMATE_ROOT}/configs/*.json"
        "${TRICHROMATE_ROOT}/data/films/*.toml" "${TRICHROMATE_ROOT}/data/print_media/*.toml")
    add_custom_command(
        OUTPUT "${generated}/simulation.metal" "${generated}/pixel_kernel.inc" "${generated}/film_matrices.inc"
               "${generated}/trichromate/manifest.json"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${generated}"
        COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${TRICHROMATE_ROOT}/src" PYTHONDONTWRITEBYTECODE=1
                "${TRICHROMATE_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/film_assets.py"
                "${TRICHROMATE_ROOT}" "${generated}"
        DEPENDS cmake/film_assets.py cmake/combined.py "${ofx}/export_look.py" "${ofx}/FilmPrint.metal"
                "${ofx}/shader_types.h" ${film_sources}
        COMMENT "Packing Trichromate Oklab film and print looks" VERBATIM)
endif()
target_sources(origin_ui PRIVATE "${generated}/pixel_kernel.inc" "${generated}/film_matrices.inc"
    "${ofx}/look.cpp" src/film.cpp src/film.h)
target_include_directories(origin_ui PRIVATE "${generated}" "${ofx}")
if(APPLE)
    qt_add_resources(origin_ui film_shader PREFIX "/film" BASE "${generated}" FILES "${generated}/simulation.metal")
    target_sources(origin_ui PRIVATE src/film.mm)
    set_source_files_properties(src/film.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
