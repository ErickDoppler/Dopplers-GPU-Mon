cmake_minimum_required(VERSION 3.20)
project(DopplersGpuMon CXX RC)
set(CMAKE_CXX_STANDARD 17)
add_executable(DopplersGpuMon WIN32 src/gui.cpp src/gpumon.rc)
target_link_libraries(DopplersGpuMon pdh gdi32 user32 comdlg32 dwmapi dxgi shell32 ole32 uuid)
if(MINGW)
  target_link_options(DopplersGpuMon PRIVATE -static -municode)
endif()
# Regenerate the icon:  g++ -O2 -o makeicon tools/makeicon.cpp && makeicon assets/gpumon.ico assets/gpumon-preview.png
