# AOS Bridge — V3 보드: esp32s3 (ESP32-S3-MINI-1) / V2 보드: esp32 (ESP-WROOM-32)
#   V3: idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 set-target esp32s3 build
#   V2: idf.py set-target esp32 build
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(gts_aos_bridge)
