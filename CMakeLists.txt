cmake_minimum_required(VERSION 3.25)
# project(EdgeTasks VERSION 0.1.5 LANGUAGES C CXX)
# project(EdgeTasks VERSION 0.1.6 LANGUAGES C CXX)
project(EdgeTasks VERSION 0.1.7 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)

if(POLICY CMP0091)
  cmake_policy(SET CMP0091 NEW)
endif()

# MSVC 运行库: Debug /MTd, Release /MT (规格 2.3)。交叉工具链(非 MSVC)忽略此属性。
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(EDGETASKS_BUILD_TESTS "Build CTest targets" ON)
set(EDGETASKS_RELEASE_REPO "" CACHE STRING "Public GitHub Releases repository (owner/name)")
if(EDGETASKS_RELEASE_REPO AND NOT EDGETASKS_RELEASE_REPO MATCHES "^[A-Za-z0-9-]+/[A-Za-z0-9_.-]+$")
  message(FATAL_ERROR "EDGETASKS_RELEASE_REPO must be a GitHub owner/name")
endif()
configure_file(resources/app_version.h.in generated/app_version.h @ONLY)

# ---------- SQLite 静态库 (C, 不套用 C++ 选项) ----------
add_library(sqlite3 STATIC third_party/sqlite/sqlite3.c)
target_include_directories(sqlite3 PUBLIC third_party/sqlite)
target_compile_definitions(sqlite3 PRIVATE
  SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DEFAULT_MEMSTATUS=0)
if(MSVC)
  target_compile_options(sqlite3 PRIVATE /utf-8 /W3 /wd4100 /wd4127 /wd4189 /wd4244 /wd4267 /wd4310 /wd4701 /wd4702 /wd4703 /wd4996)
  set_target_properties(sqlite3 PROPERTIES COMPILE_FLAGS "/TC")
else()
  target_compile_options(sqlite3 PRIVATE -w)
endif()

# ---------- EtCore: 域层, 不含 HWND ----------
add_library(EtCore STATIC
  src/domain/et_unicode.cpp
  src/domain/et_rules.cpp
  src/application/et_update.cpp)
target_include_directories(EtCore PUBLIC src)
add_library(EtFeedback STATIC src/application/et_feedback.cpp)
target_include_directories(EtFeedback PUBLIC src)

# ---------- EtStorage ----------
add_library(EtStorage STATIC
  src/storage/et_sqlite.cpp
  src/storage/et_store.cpp
  src/application/et_markdown.cpp
  src/application/et_services.cpp)
target_link_libraries(EtStorage PUBLIC EtCore sqlite3)

if(MSVC)
  # 自有 C++ 代码选项 (规格 2.3)
  set(ET_CPP_FLAGS /utf-8 /W4 /permissive- /EHsc)
  target_compile_options(EtFeedback PRIVATE ${ET_CPP_FLAGS})
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>
                      $<$<COMPILE_LANGUAGE:CXX>:/W4>
                      $<$<COMPILE_LANGUAGE:CXX>:/permissive->
                      $<$<COMPILE_LANGUAGE:CXX>:/EHsc>)
endif()

# ---------- 测试 ----------
if(EDGETASKS_BUILD_TESTS)
  include(CTest)
  enable_testing()
  add_executable(test_domain tests/test_domain.cpp)
  target_link_libraries(test_domain PRIVATE EtCore)
  add_test(NAME domain COMMAND test_domain)

  add_executable(test_storage tests/test_storage.cpp)
  target_link_libraries(test_storage PRIVATE EtStorage)
  add_test(NAME storage COMMAND test_storage)

  add_executable(test_markdown tests/test_markdown.cpp)
  target_link_libraries(test_markdown PRIVATE EtStorage)
  add_test(NAME markdown COMMAND test_markdown)
  add_executable(test_feedback tests/test_feedback.cpp)
  target_link_libraries(test_feedback PRIVATE EtFeedback)
  add_test(NAME feedback COMMAND test_feedback)
  add_executable(test_update tests/test_update.cpp)
  target_link_libraries(test_update PRIVATE EtCore)
  add_test(NAME update COMMAND test_update)
endif()

# ---------- GUI 目标 (仅 Windows) ----------
if(WIN32)
  # add_executable(EdgeTasks WIN32 src/app/main.cpp ...): 窗口实现拆成库供无界面回归测试复用。
  add_library(EtWinUi STATIC
    src/platform/et_platform.cpp
    src/application/et_worker.cpp
    src/ui/et_app.cpp
    src/ui/et_form.cpp
    src/ui/et_skin.cpp
    src/ui/et_color.cpp
    src/ui/et_calendar.cpp
    src/ui/et_import.cpp
    src/ui/et_feedback_dialog.cpp
    src/ui/et_about.cpp
    src/ui/et_m2.cpp)
  target_link_libraries(EtWinUi PUBLIC EtStorage
    user32 gdi32 comctl32 comdlg32 shell32 ole32 uuid oleaut32 advapi32 normaliz PRIVATE EtFeedback winhttp)
  target_compile_definitions(EtWinUi PUBLIC
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_include_directories(EtWinUi PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  add_executable(EdgeTasks WIN32 src/app/main.cpp)
  target_link_libraries(EdgeTasks PRIVATE EtWinUi)
  target_include_directories(EdgeTasks PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  # A fresh filename gives Explorer a new cache key without clearing the user's icon caches.
  set(ET_VERSIONED_EXE EdgeTasks-${PROJECT_VERSION}.exe)
  add_custom_target(et_release_copy ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:EdgeTasks>"
            "$<TARGET_FILE_DIR:EdgeTasks>/${ET_VERSIONED_EXE}"
    DEPENDS EdgeTasks VERBATIM)
  if(EDGETASKS_BUILD_TESTS)
    add_executable(test_win_ui tests/test_win_ui.cpp)
    target_link_libraries(test_win_ui PRIVATE EtWinUi)
    target_include_directories(test_win_ui PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
    add_test(NAME win_ui COMMAND test_win_ui)
    add_executable(test_win_accent tests/test_win_accent.cpp)
    target_link_libraries(test_win_accent PRIVATE EtWinUi)
    add_test(NAME win_accent COMMAND test_win_accent)
    add_executable(test_win_icon tests/test_win_icon.cpp)
    target_compile_definitions(test_win_icon PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(test_win_icon PRIVATE shell32 user32 gdi32)
    add_dependencies(test_win_icon et_release_copy)
    add_test(NAME win_icon COMMAND test_win_icon EdgeTasks.exe ${ET_VERSIONED_EXE})
  endif()
  if(NOT MSVC)
    # 入口 = wWinMainCRTStartup (仅 GUI 目标)
    target_compile_options(EdgeTasks PRIVATE -municode)
    target_link_options(EdgeTasks PRIVATE -municode)
  endif()

  # 资源: MSVC 用 rc, zig 交叉用 zig rc + 直接链 .res
  if(MSVC)
    enable_language(RC)
    target_sources(EdgeTasks PRIVATE resources/app.rc)
  else()
    find_program(ZIG_RC_COMPILER zig HINTS $ENV{ZIG})
    if(ZIG_RC_COMPILER)
      add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/app.res
        COMMAND ${ZIG_RC_COMPILER} rc /I ${CMAKE_CURRENT_BINARY_DIR}/generated /fo ${CMAKE_CURRENT_BINARY_DIR}/app.res
                ${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc
        DEPENDS resources/app.rc resources/app.manifest resources/app.ico ${CMAKE_CURRENT_BINARY_DIR}/generated/app_version.h
        VERBATIM)
      add_custom_target(et_res DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/app.res)
      add_dependencies(EdgeTasks et_res)
      target_link_options(EdgeTasks PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/app.res)
      set_property(TARGET EdgeTasks APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/app.res)
    endif()
    # zig cc 不透传 -subsystem: 链接后改写 PE 头为 GUI
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_custom_command(TARGET EdgeTasks POST_BUILD
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/pe_set_gui.py
              $<TARGET_FILE:EdgeTasks>
      VERBATIM)
  endif()
endif()
