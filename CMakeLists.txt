cmake_minimum_required(VERSION 3.20)
project(FeatherExplorer LANGUAGES CXX RC)

# 버전: CI가 -DFE_VERSION=0.2.N 으로 넘겨줌
set(FE_VERSION "0.2.0" CACHE STRING "프로그램 버전")
string(REPLACE "." ";" _fe_ver_list "${FE_VERSION}")
list(GET _fe_ver_list 0 FE_VER_MAJOR)
list(GET _fe_ver_list 1 FE_VER_MINOR)
list(GET _fe_ver_list 2 FE_VER_PATCH)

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
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00
  FE_VERSION="${FE_VERSION}" FE_VER_MAJOR=${FE_VER_MAJOR} FE_VER_MINOR=${FE_VER_MINOR} FE_VER_PATCH=${FE_VER_PATCH})

set(CORE_SOURCES src/util.cpp src/fileops.cpp)
set(APP_SOURCES
  src/main.cpp src/gfx.cpp src/settings.cpp src/model.cpp src/shell.cpp
  src/filelist.cpp src/pane.cpp src/ui.cpp src/opsui.cpp src/mainwnd.cpp src/integration.cpp
  src/quickview.cpp src/quickmenu.cpp src/previewdata.cpp src/navpane.cpp src/explorerwatch.cpp
  res/app.rc)

set(WIN_LIBS d2d1 dwrite windowscodecs ole32 oleaut32 shell32 shlwapi comctl32 uuid user32 gdi32 advapi32 dwmapi uxtheme
  mfplat mfplay mfuuid propsys shcore)

add_executable(FeatherExplorer WIN32 ${APP_SOURCES} ${CORE_SOURCES})
target_link_libraries(FeatherExplorer PRIVATE ${WIN_LIBS})
if(MSVC)
  # 미리보기의 PDF: 윈도 내장 PDF 엔진(C++/WinRT)
  target_link_libraries(FeatherExplorer PRIVATE windowsapp)
  target_compile_options(FeatherExplorer PRIVATE /bigobj)
  target_link_options(FeatherExplorer PRIVATE /MANIFEST:NO)
else()
  target_link_options(FeatherExplorer PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

# 파일 작업 자동 시험
add_executable(test_fileops tests/test_fileops.cpp ${CORE_SOURCES} src/previewdata.cpp src/quickmenu.cpp)
target_link_libraries(test_fileops PRIVATE ole32 oleaut32 shell32 shlwapi uuid advapi32 windowscodecs propsys)
if(NOT MSVC)
  target_link_options(test_fileops PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

enable_testing()
add_test(NAME fileops COMMAND test_fileops)

# ── 설치 프로그램 (MSI를 먼저 만든 뒤 -DFE_SETUP_MSI=<경로> 로 다시 구성해 빌드) ──
set(FE_SETUP_MSI "" CACHE FILEPATH "설치 프로그램 안에 넣을 MSI")
set(FE_SETUP_FONTS "${CMAKE_BINARY_DIR}/setup-fonts" CACHE PATH "설치 화면용 작은 글꼴 폴더")
if(FE_SETUP_MSI)
  file(TO_CMAKE_PATH "${FE_SETUP_MSI}" FE_SETUP_MSI_RC)
  file(TO_CMAKE_PATH "${FE_SETUP_FONTS}" FE_SETUP_FONTS_RC)
  configure_file(setup/assets.rc.in ${CMAKE_BINARY_DIR}/setup_assets.rc @ONLY)
  add_executable(FeatherExplorerSetup WIN32 setup/setup.cpp src/gfx.cpp ${CORE_SOURCES} setup/setup.rc)
  set_source_files_properties(setup/setup.rc PROPERTIES
    OBJECT_DEPENDS "${FE_SETUP_MSI}"
    INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/res;${CMAKE_SOURCE_DIR}/setup;${CMAKE_BINARY_DIR}")
  target_link_libraries(FeatherExplorerSetup PRIVATE ${WIN_LIBS} msi)
  if(MSVC)
    target_link_options(FeatherExplorerSetup PRIVATE /MANIFEST:NO)
  else()
    target_link_options(FeatherExplorerSetup PRIVATE -municode -static -static-libgcc -static-libstdc++)
  endif()
endif()
