cmake_minimum_required(VERSION 3.16)
project(CapyBrowser VERSION 0.8.3 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(CAPY_ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(CAPY_BUILD_TESTS "Build desktop test suite" ON)

set(CAPY_CODECS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../CapyCodecs" CACHE PATH "Path to CapyCodecs repo")

file(GLOB CAPY_CORE_SRCS
  "src/url/*.c"
  "src/text/*.c"
  "src/html/*.c"
  "src/css/*.c"
  "src/layout/*.c"
  "src/displaylist/*.c"
  "src/download/*.c"
  "src/session/*.c"
  "src/forms/*.c"
  "src/js/*.c"
  "src/page/*.c"
  "src/codec/*.c"
)

file(GLOB CAPY_CODECS_IMG_SRCS
  "${CAPY_CODECS_ROOT}/src/image/*.c"
)

set(CAPY_CODECS_VIDEO_SRCS
  "${CAPY_CODECS_ROOT}/src/video/video_decode.c"
  "${CAPY_CODECS_ROOT}/src/video/video_containers.c"
  "${CAPY_CODECS_ROOT}/src/video/video_caps.c"
  "${CAPY_CODECS_ROOT}/src/video/mp4_demux.c"
  "${CAPY_CODECS_ROOT}/src/video/mp4_audio_demux.c"
  "${CAPY_CODECS_ROOT}/src/video/mp4_frag.c"
  "${CAPY_CODECS_ROOT}/src/video/mp4_stream.c"
  "${CAPY_CODECS_ROOT}/src/video/webm_demux.c"
  "${CAPY_CODECS_ROOT}/src/video/webm_stream.c"
  "${CAPY_CODECS_ROOT}/src/video/vp8_pred.c"
  "${CAPY_CODECS_ROOT}/src/video/vp8_decode.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_opus_probe.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_bitstream.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_cavlc.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_cabac.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_pred.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_mb.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_mb_intra.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_mb_inter.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_tx8x8.c"
  "${CAPY_CODECS_ROOT}/src/video/h264_decode.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_probs.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_bool.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_header.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_txfm.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_intra.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_tile.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_loopfilter.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_inter.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_prob_adapt.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_dec_mode.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_hbd.c"
  "${CAPY_CODECS_ROOT}/src/video/vp9_decoder.c"
  "${CAPY_CODECS_ROOT}/src/video/av1_obu.c"
  "${CAPY_CODECS_ROOT}/src/video/av1_entropy.c"
  "${CAPY_CODECS_ROOT}/src/video/av1_frame.c"
)

set(CAPY_CODECS_AUDIO_SRCS
  "${CAPY_CODECS_ROOT}/src/audio/audio.c"
  "${CAPY_CODECS_ROOT}/src/audio/wav_decode.c"
  "${CAPY_CODECS_ROOT}/src/audio/ogg_reader.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_decode.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_query.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_headers.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_codebook.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_setup.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_huffman.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_vq.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_floor1.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_floor1_packet.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_residue.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_coupling.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_floor1_gain.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_mapping.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_residue_decode.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_packet.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_window.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_mdct.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_synthesis.c"
  "${CAPY_CODECS_ROOT}/src/audio/vorbis_audio_packet.c"
  "${CAPY_CODECS_ROOT}/src/audio/aac_decode.c"
  "${CAPY_CODECS_ROOT}/src/audio/aac_syntax.c"
  "${CAPY_CODECS_ROOT}/src/audio/flac_decode.c"
  "${CAPY_CODECS_ROOT}/src/audio/webm_vorbis.c"
)

set(CAPY_APP_SRCS
  "app/capybrowser_app.c"
  "app/capybrowser_runtime.c"
  "app/capybrowser_media.c"
  "app/capybrowser_iframe.c"
  "app/capybrowser_video.c"
  "app/capybrowser_audio.c"
  "app/capybrowser_chrome.c"
  "app/capybrowser_devtools.c"
  "app/capybrowser_render.c"
  "app/capybrowser_svg.c"
)

set(CAPY_CORE_INCLUDES
  "${CMAKE_CURRENT_SOURCE_DIR}/platform"
  "${CMAKE_CURRENT_SOURCE_DIR}/app"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/adapter"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/codec"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/css"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/displaylist"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/download"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/forms"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/html"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/js"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/layout"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/page"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/session"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/text"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/url"
  "${CAPY_CODECS_ROOT}/src/image"
  "${CAPY_CODECS_ROOT}/src/video"
  "${CAPY_CODECS_ROOT}/src/audio"
)

if(UNIX AND NOT APPLE)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(CAPY_DEPS REQUIRED
    gtk+-3.0
    cairo
    freetype2
    openssl
    libbrotlidec
    zlib
    libnghttp2
  )
  set(CAPY_PLAT_SRCS
    "platform/linux/plat_linux_sys.c"
    "platform/linux/plat_linux_window.c"
    "platform/linux/plat_linux_font.c"
    "platform/linux/plat_linux_net.c"
    "platform/linux/plat_linux_h2.c"
  )
  set(CAPY_PLAT_LIBS ${CAPY_DEPS_LIBRARIES} m pthread dl)
  set(CAPY_PLAT_INCS ${CAPY_DEPS_INCLUDE_DIRS})
  set(CAPY_PLAT_LDIRS ${CAPY_DEPS_LIBRARY_DIRS})
  set(CAPY_PLAT_CFLAGS ${CAPY_DEPS_CFLAGS_OTHER})
elseif(WIN32)
  set(CAPY_PLAT_SRCS
    "platform/windows/plat_win32_window.c"
    "platform/windows/plat_win32_font.c"
    "platform/windows/plat_win32_net.c"
    "platform/windows/plat_win32_sys.c"
  )
  set(CAPY_PLAT_LIBS winhttp bcrypt winmm user32 gdi32 shell32 ole32)
  set(CAPY_PLAT_INCS "")
  set(CAPY_PLAT_LDIRS "")
  set(CAPY_PLAT_CFLAGS "")
elseif(APPLE)
  enable_language(OBJC)
  set(CAPY_PLAT_SRCS
    "platform/macos/plat_macos_window.m"
    "platform/macos/plat_macos_net.m"
    "platform/macos/plat_macos_sys.m"
  )
  set(CAPY_PLAT_LIBS
    "-framework Cocoa"
    "-framework CoreGraphics"
    "-framework CoreText"
    "-framework Foundation"
    "-framework AudioToolbox"
  )
  set(CAPY_PLAT_INCS "")
  set(CAPY_PLAT_LDIRS "")
  set(CAPY_PLAT_CFLAGS "-fobjc-arc")
else()
  message(FATAL_ERROR "Unsupported platform for CapyBrowser desktop build")
endif()

add_library(capybrowser_core STATIC
  ${CAPY_CORE_SRCS}
  ${CAPY_CODECS_IMG_SRCS}
  ${CAPY_CODECS_VIDEO_SRCS}
  ${CAPY_CODECS_AUDIO_SRCS}
  ${CAPY_APP_SRCS}
  ${CAPY_PLAT_SRCS}
)

target_include_directories(capybrowser_core PUBLIC ${CAPY_CORE_INCLUDES} ${CAPY_PLAT_INCS})
target_compile_definitions(capybrowser_core PUBLIC
  CAPYOS_HAVE_CAPYCODECS_AAC
  CAPYOS_HAVE_CAPYCODECS_FLAC
  CAPYOS_HAVE_CAPYCODECS_WEBM_VORBIS
  CAPYOS_HAVE_CAPYCODECS_VP9
)
target_link_directories(capybrowser_core PUBLIC ${CAPY_PLAT_LDIRS})
target_link_libraries(capybrowser_core PUBLIC ${CAPY_PLAT_LIBS})

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(capybrowser_core PRIVATE -Wall -Wextra -Werror ${CAPY_PLAT_CFLAGS})
  if(CAPY_ENABLE_ASAN)
    target_compile_options(capybrowser_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(capybrowser_core PUBLIC -fsanitize=address,undefined)
  endif()
endif()

add_executable(capybrowser-desktop app/capybrowser_main.c)
target_link_libraries(capybrowser-desktop PRIVATE capybrowser_core)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(capybrowser-desktop PRIVATE -Wall -Wextra -Werror)
endif()

if(CAPY_BUILD_TESTS)
  enable_testing()
  add_executable(test_desktop app/test_desktop.c)
  target_link_libraries(test_desktop PRIVATE capybrowser_core)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test_desktop PRIVATE -Wall -Wextra -Werror)
  endif()
  add_test(NAME capybrowser_desktop_tests COMMAND test_desktop)
endif()

install(TARGETS capybrowser-desktop RUNTIME DESTINATION bin)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/docs/cross-platform.md")
  install(FILES docs/cross-platform.md DESTINATION share/doc/capybrowser)
endif()

set(CPACK_PACKAGE_NAME "capybrowser")
set(CPACK_PACKAGE_VENDOR "CapyOS Ecosystem")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Portable C11 graphical web browser with TLS 1.3, HTTP/2, Brotli, CapyJS 2.0, and CapyCodecs")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "capybrowser-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
if(WIN32)
  set(CPACK_GENERATOR "ZIP")
elseif(APPLE)
  set(CPACK_GENERATOR "DragNDrop;TGZ")
else()
  set(CPACK_GENERATOR "TGZ")
endif()
include(CPack)
