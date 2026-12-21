# Link the same transform as the Resolve effect. Only the build needs the
# adjacent checkout. The finished app contains the whole look catalog.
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
    OUTPUT "${generated}/catalog.cpp" "${generated}/pixel_kernel.inc" "${generated}/film_matrices.inc"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${generated}"
    COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${TRICHROMATE_ROOT}/src" PYTHONDONTWRITEBYTECODE=1
            "${TRICHROMATE_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/film_assets.py"
            "${TRICHROMATE_ROOT}" "${generated}"
    COMMAND Qt6::rcc --name origin_film --no-compress -o "${generated}/catalog.cpp" "${generated}/catalog.qrc"
    DEPENDS cmake/film_assets.py "${ofx}/export_look.py" "${ofx}/FilmPrint.metal"
            "${ofx}/shader_types.h" ${film_sources}
    COMMENT "Packing Trichromate Oklab film and print looks" VERBATIM)
target_sources(origin_ui PRIVATE "${generated}/catalog.cpp" "${generated}/pixel_kernel.inc"
    "${ofx}/look.cpp" src/film.cpp src/film.h)
target_include_directories(origin_ui PRIVATE "${generated}" "${ofx}")
if(APPLE)
    target_sources(origin_ui PRIVATE src/film.mm)
    set_source_files_properties(src/film.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
