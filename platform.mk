# CapyBrowser cross-platform desktop Makefile (Linux runnable host build).
# Does not modify or conflict with CapyBrowser/Makefile (core validation).

CC ?= cc
PYTHON ?= python3
BUILD_DIR := build
CODECS_DIR := ../CapyCodecs
VERSION_STR := $(shell cat VERSION)

PKGS := gtk+-3.0 cairo freetype2 openssl libbrotlidec zlib libnghttp2
PKG_CFLAGS := $(shell pkg-config --cflags $(PKGS))
PKG_LIBS := $(shell pkg-config --libs $(PKGS)) -lm -lpthread -ldl

BASE_CFLAGS := -std=c11 -Wall -Wextra -Werror -O2 -g \
  -DCAPYOS_HAVE_CAPYCODECS_AAC -DCAPYOS_HAVE_CAPYCODECS_FLAC \
  -DCAPYOS_HAVE_CAPYCODECS_WEBM_VORBIS -DCAPYOS_HAVE_CAPYCODECS_VP9
SAN_CFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer

ifeq ($(SANITIZE),1)
  EXTRA_CFLAGS += $(SAN_CFLAGS)
  EXTRA_LDFLAGS += $(SAN_CFLAGS)
endif

INCLUDES := \
  -Iplatform \
  -Iapp \
  -Isrc/adapter \
  -Isrc/codec \
  -Isrc/css \
  -Isrc/displaylist \
  -Isrc/download \
  -Isrc/forms \
  -Isrc/html \
  -Isrc/js \
  -Isrc/layout \
  -Isrc/page \
  -Isrc/session \
  -Isrc/text \
  -Isrc/url \
  -I$(CODECS_DIR)/src/image \
  -I$(CODECS_DIR)/src/video \
  -I$(CODECS_DIR)/src/audio

CORE_SRCS := $(sort \
  $(wildcard src/url/*.c) \
  $(wildcard src/text/*.c) \
  $(wildcard src/html/*.c) \
  $(wildcard src/css/*.c) \
  $(wildcard src/layout/*.c) \
  $(wildcard src/displaylist/*.c) \
  $(wildcard src/download/*.c) \
  $(wildcard src/session/*.c) \
  $(wildcard src/forms/*.c) \
  $(wildcard src/js/*.c) \
  $(wildcard src/page/*.c) \
  $(wildcard src/codec/*.c) \
)

CODECS_IMG_SRCS := $(sort $(wildcard $(CODECS_DIR)/src/image/*.c))
CODECS_VIDEO_SRCS := $(addprefix $(CODECS_DIR)/src/video/, \
  video_decode.c video_containers.c video_caps.c mp4_demux.c \
  mp4_audio_demux.c mp4_frag.c mp4_stream.c webm_demux.c webm_stream.c \
  vp8_pred.c vp8_decode.c vp9_opus_probe.c h264_bitstream.c h264_cavlc.c \
  h264_cabac.c h264_pred.c h264_mb.c h264_mb_intra.c h264_mb_inter.c \
  h264_tx8x8.c h264_decode.c \
  vp9_probs.c vp9_bool.c vp9_header.c vp9_txfm.c vp9_intra.c vp9_tile.c \
  vp9_loopfilter.c vp9_inter.c vp9_prob_adapt.c vp9_dec_mode.c vp9_hbd.c vp9_decoder.c \
  av1_obu.c av1_entropy.c av1_frame.c)

CODECS_AUDIO_SRCS := $(addprefix $(CODECS_DIR)/src/audio/, \
  audio.c wav_decode.c ogg_reader.c vorbis_decode.c vorbis_query.c \
  vorbis_headers.c vorbis_codebook.c vorbis_setup.c vorbis_huffman.c \
  vorbis_vq.c vorbis_floor1.c vorbis_floor1_packet.c vorbis_residue.c \
  vorbis_coupling.c vorbis_floor1_gain.c vorbis_mapping.c \
  vorbis_residue_decode.c vorbis_packet.c vorbis_window.c vorbis_mdct.c \
  vorbis_synthesis.c vorbis_audio_packet.c \
  aac_decode.c aac_syntax.c flac_decode.c webm_vorbis.c)

APP_SRCS := \
  app/capybrowser_app.c \
  app/capybrowser_runtime.c \
  app/capybrowser_media.c \
  app/capybrowser_iframe.c \
  app/capybrowser_video.c \
  app/capybrowser_audio.c \
  app/capybrowser_chrome.c \
  app/capybrowser_devtools.c \
  app/capybrowser_render.c \
  app/capybrowser_svg.c

PLAT_LINUX_SRCS := \
  platform/linux/plat_linux_sys.c \
  platform/linux/plat_linux_window.c \
  platform/linux/plat_linux_font.c \
  platform/linux/plat_linux_net.c \
  platform/linux/plat_linux_h2.c

DESKTOP_BIN := $(BUILD_DIR)/capybrowser-desktop
DESKTOP_TEST_BIN := $(BUILD_DIR)/test_desktop
DIST_DIR := $(BUILD_DIR)/dist/capybrowser-linux-x86_64
DIST_TAR := $(BUILD_DIR)/dist/capybrowser-$(VERSION_STR)-linux-x86_64.tar.gz

.PHONY: desktop test-desktop dist-linux clean-desktop

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

desktop: $(DESKTOP_BIN)

$(DESKTOP_BIN): $(CORE_SRCS) $(CODECS_IMG_SRCS) $(CODECS_VIDEO_SRCS) $(CODECS_AUDIO_SRCS) $(APP_SRCS) $(PLAT_LINUX_SRCS) app/capybrowser_main.c | $(BUILD_DIR)
	$(CC) $(BASE_CFLAGS) $(EXTRA_CFLAGS) $(INCLUDES) $(PKG_CFLAGS) \
	  $(CORE_SRCS) $(CODECS_IMG_SRCS) $(CODECS_VIDEO_SRCS) $(CODECS_AUDIO_SRCS) $(APP_SRCS) $(PLAT_LINUX_SRCS) app/capybrowser_main.c \
	  $(EXTRA_LDFLAGS) $(PKG_LIBS) -o $@
	chmod 755 $@

$(DESKTOP_TEST_BIN): $(CORE_SRCS) $(CODECS_IMG_SRCS) $(CODECS_VIDEO_SRCS) $(CODECS_AUDIO_SRCS) $(APP_SRCS) $(PLAT_LINUX_SRCS) app/test_desktop.c | $(BUILD_DIR)
	$(CC) $(BASE_CFLAGS) $(SAN_CFLAGS) $(INCLUDES) $(PKG_CFLAGS) \
	  $(CORE_SRCS) $(CODECS_IMG_SRCS) $(CODECS_VIDEO_SRCS) $(CODECS_AUDIO_SRCS) $(APP_SRCS) $(PLAT_LINUX_SRCS) app/test_desktop.c \
	  $(SAN_CFLAGS) $(PKG_LIBS) -o $@
	chmod 755 $@

test-desktop: $(DESKTOP_TEST_BIN)
	ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 $(DESKTOP_TEST_BIN)

dist-linux: desktop
	rm -rf $(DIST_DIR) $(DIST_TAR)
	mkdir -p $(DIST_DIR)/bin $(DIST_DIR)/share/applications $(DIST_DIR)/share/icons/hicolor/scalable/apps
	cp $(DESKTOP_BIN) $(DIST_DIR)/bin/capybrowser-desktop
	printf '[Desktop Entry]\nName=CapyBrowser\nComment=Portable C11 Web Browser\nExec=capybrowser-desktop %%u\nIcon=capybrowser\nTerminal=false\nType=Application\nCategories=Network;WebBrowser;\n' > $(DIST_DIR)/share/applications/capybrowser.desktop
	printf '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64"><circle cx="32" cy="32" r="28" fill="#0f766e"/><circle cx="32" cy="32" r="14" fill="#ffffff"/></svg>\n' > $(DIST_DIR)/share/icons/hicolor/scalable/apps/capybrowser.svg
	printf 'CapyBrowser %s (Linux x86_64)\nRun: ./bin/capybrowser-desktop [url]\nHeadless: ./bin/capybrowser-desktop --headless-png https://example.com/ out.png\n' "$(VERSION_STR)" > $(DIST_DIR)/README.txt
	tar -C $(BUILD_DIR)/dist -czf $(DIST_TAR) capybrowser-linux-x86_64
	@echo "Packaged: $(DIST_TAR)"

clean-desktop:
	rm -rf $(DESKTOP_BIN) $(DESKTOP_TEST_BIN) $(BUILD_DIR)/dist build-cmake
