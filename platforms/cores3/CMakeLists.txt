# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# Kreisel for the M5Stack CoreS3 (ESP-IDF 5.5): built by platforms/cores3/build.sh, which writes the source list and the
# defines (platforms/platforms.toml, [platform.cores3]) and the generated headers into KREISEL_GEN first.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(kreisel_cores3)
