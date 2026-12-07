# wrover-linux loader: build with your own ESP-IDF (tested with v6.1.1)
#   . $IDF_PATH/export.sh && idf.py build
cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# only what the loader needs: keeps the build to a couple of hundred objects
idf_build_set_property(MINIMAL_BUILD ON)
project(wrover_linux_loader)
