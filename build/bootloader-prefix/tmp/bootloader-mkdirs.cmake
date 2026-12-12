# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file LICENSE.rst or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION ${CMAKE_VERSION}) # this file comes with cmake

# If CMAKE_DISABLE_SOURCE_CHANGES is set to true and the source directory is an
# existing directory in our source tree, calling file(MAKE_DIRECTORY) on it
# would cause a fatal error, even though it would be a no-op.
if(NOT EXISTS "/home/kali/esp-idf-v5.4.5/components/bootloader/subproject")
  file(MAKE_DIRECTORY "/home/kali/esp-idf-v5.4.5/components/bootloader/subproject")
endif()
file(MAKE_DIRECTORY
  "/home/kali/codes/esp/esp32c3/build/bootloader"
  "/home/kali/codes/esp/esp32c3/build/bootloader-prefix"
  "/home/kali/codes/esp/esp32c3/build/bootloader-prefix/tmp"
  "/home/kali/codes/esp/esp32c3/build/bootloader-prefix/src/bootloader-stamp"
  "/home/kali/codes/esp/esp32c3/build/bootloader-prefix/src"
  "/home/kali/codes/esp/esp32c3/build/bootloader-prefix/src/bootloader-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/kali/codes/esp/esp32c3/build/bootloader-prefix/src/bootloader-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/kali/codes/esp/esp32c3/build/bootloader-prefix/src/bootloader-stamp${cfgdir}") # cfgdir has leading slash
endif()
