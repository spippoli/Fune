# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# The groups and the CoreS3's own files, as platforms/platforms.toml lists them: build.sh writes them into
# ${KREISEL_GEN}/kbuild.cmake (tools/kbuild.py needs Python 3.11, the IDF image has 3.10), with the fonts, icons and tables.
if(NOT DEFINED ENV{KREISEL_GEN} OR NOT EXISTS "$ENV{KREISEL_GEN}/kbuild.cmake")
    message(FATAL_ERROR "build with platforms/cores3/build.sh (KREISEL_GEN: the generated list and headers)")
endif()
set(GEN $ENV{KREISEL_GEN})
include(${GEN}/kbuild.cmake)   # KREISEL_ROOT, KREISEL_SOURCES (relative to it), KREISEL_DEFINES
set(SRCS)
foreach(F ${KREISEL_SOURCES})
    list(APPEND SRCS ${KREISEL_ROOT}/${F})
endforeach()
idf_component_register(SRCS ${SRCS}
                       INCLUDE_DIRS "." "${KREISEL_ROOT}/src" "${KREISEL_ROOT}/src/ui" "${KREISEL_ROOT}/third_party/pendel-dsp" "${GEN}"
                       PRIV_REQUIRES esp_driver_i2c esp_driver_i2s esp_driver_spi esp_driver_gpio esp_timer esp_psram spiffs
                       LDFRAGMENTS "linker.lf")
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${KREISEL_DEFINES})
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu11 -Wno-unused-function -Wno-unused-variable -Wno-format-truncation)
