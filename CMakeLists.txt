cmake_minimum_required(VERSION 3.20)
project(FeatherExplorer VERSION 0.1.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
  # 정적 런타임: 설치할 때 VC++ 재배포 패키지가 필요 없도록
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/utf-8 /W3 /permissive- /EHsc /MP)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wno-unknown-pragmas -Wno-missing-field-initializers)
endif()
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)

set(CORE_SOURCES src/util.cpp src/fileops.cpp)
set(APP_SOURCES
  src/main.cpp src/gfx.cpp src/settings.cpp src/model.cpp src/shell.cpp
  src/filelist.cpp src/pane.cpp src/opsui.cpp src/mainwnd.cpp src/integration.cpp
  res/app.rc)

set(WIN_LIBS d2d1 dwrite windowscodecs ole32 oleaut32 shell32 shlwapi comctl32 uuid user32 gdi32 advapi32)

add_executable(FeatherExplorer WIN32 ${APP_SOURCES} ${CORE_SOURCES})
target_link_libraries(FeatherExplorer PRIVATE ${WIN_LIBS})
if(MSVC)
  target_link_options(FeatherExplorer PRIVATE /MANIFEST:NO)
else()
  target_link_options(FeatherExplorer PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

# 파일 작업 자동 시험
add_executable(test_fileops tests/test_fileops.cpp ${CORE_SOURCES})
target_link_libraries(test_fileops PRIVATE ole32 shell32 shlwapi uuid advapi32)
if(NOT MSVC)
  target_link_options(test_fileops PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

enable_testing()
add_test(NAME fileops COMMAND test_fileops)
