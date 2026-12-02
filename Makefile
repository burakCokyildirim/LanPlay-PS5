SHELL := /bin/bash
.DEFAULT_GOAL := app

HOST_CXX ?= $(shell command -v clang++-18 >/dev/null 2>&1 && echo clang++-18 || echo clang++)
OPENGL_SDK := .deps/ps5-opengl/current
# 1 builds the Cloud Play catalog, PSN setup and cloud streaming views (D-007);
# the default LAN-only build compiles them out: make app LANPLAY_ENABLE_CLOUD=1
LANPLAY_ENABLE_CLOUD ?= 0
APP_DEFINITIONS := CLOUDPLAY_PS5=1 LANPLAY_ENABLE_CLOUD=$(LANPLAY_ENABLE_CLOUD) SDL_MAIN_HANDLED SDL_STATIC_LIB GL_GLEXT_PROTOTYPES=1
APP_INCLUDE_PATHS := $(OPENGL_SDK)/include include src third_party third_party/chiaki-cloud/lib/include build/chiaki-ps5/lib/include build/chiaki-ps5/lib/protobuf
APP_STATIC_ARCHIVES := build/chiaki-ps5/lib/libchiaki.a build/json-c-ps5/libjson-c.a build/chiaki-ps5/third-party/nanopb/libprotobuf-nanopb.a build/chiaki-ps5/third-party/libjerasure.a build/chiaki-ps5/third-party/libgf_complete.a build/chiaki-ps5/_deps/miniupnpc-build/libminiupnpc.a build/obj/libemutls.a .deps/ps5-opengl/libps5opengl-group.a
APP_IMPORT_STUBS := $(OPENGL_SDK)/lib/libSceAgc.so $(OPENGL_SDK)/lib/libSceAgcDriver.so
PACBREW_PACKAGES := sdl2 libcurl json-c libevent openssl opus libjpeg
export APP_DEFINITIONS APP_INCLUDE_PATHS APP_STATIC_ARCHIVES APP_IMPORT_STUBS PACBREW_PACKAGES

.PHONY: app ffpkg ffpfsc release-packages libc chiaki json-c emutls opengl doctor deps test web-test allocator-test deploy undeploy clean

doctor:
	@bash tools/doctor.sh

deps:
	@bash tools/setup-native-dependencies.sh
	@bash tools/prepare-opengl.sh

opengl:
	@bash tools/prepare-opengl.sh

build/runtime-shim/libc.prx:
	@bash tools/rebuild-libc.sh

libc: build/runtime-shim/libc.prx

chiaki:
	@bash tools/build-chiaki-ps5.sh

json-c:
	@bash tools/build-json-c-ps5.sh

emutls:
	@bash tools/build-emutls.sh

app: build/runtime-shim/libc.prx chiaki json-c emutls opengl
	@bash tools/build.sh Folder

ffpkg: build/runtime-shim/libc.prx chiaki json-c emutls opengl
	@bash tools/build.sh Ffpkg

ffpfsc: build/runtime-shim/libc.prx chiaki json-c emutls opengl
	@bash tools/build.sh Ffpfsc

release-packages: build/runtime-shim/libc.prx chiaki json-c emutls opengl
	@bash tools/build.sh All

test:
	@mkdir -p build/tests
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_hosts.cpp src/storage_io.cpp tests/test_lan_hosts_edit.cpp -o build/tests/test_lan_hosts_edit
	@build/tests/test_lan_hosts_edit
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -pthread -Iinclude -Ithird_party \
		src/lan_discovery.cpp src/lan_discovery_model.cpp src/lan_hosts.cpp src/storage_io.cpp \
		src/app_log.cpp tests/test_lan_discovery.cpp -o build/tests/test_lan_discovery
	@build/tests/test_lan_discovery
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/credentials.cpp src/cloud_settings.cpp src/cloud_access_setup.cpp src/psn_account_exchange.cpp \
		src/credential_http.cpp src/cloud_catalog.cpp src/recent_launches.cpp src/storage_io.cpp src/app_log.cpp \
		tests/test_cloudplay.cpp -o build/tests/test_cloudplay
	@build/tests/test_cloudplay
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_hosts.cpp src/storage_io.cpp tests/test_lan_hosts.cpp -o build/tests/test_lan_hosts
	@build/tests/test_lan_hosts
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_state.cpp src/lan_hosts.cpp src/storage_io.cpp tests/test_lan_state.cpp \
		-o build/tests/test_lan_state
	@build/tests/test_lan_state
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_consoles.cpp src/lan_state.cpp src/lan_hosts.cpp src/storage_io.cpp tests/test_lan_consoles.cpp \
		-o build/tests/test_lan_consoles
	@build/tests/test_lan_consoles
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_host_import.cpp src/lan_regist.cpp src/lan_hosts.cpp src/storage_io.cpp \
		tests/test_lan_registration.cpp -o build/tests/test_lan_registration
	@build/tests/test_lan_registration
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -pthread -Iinclude -Ithird_party \
		src/lan_setup_routes.cpp src/lan_host_import.cpp src/lan_regist.cpp src/lan_hosts.cpp \
		src/lan_account.cpp src/psn_account_exchange.cpp src/lan_psn_tokens.cpp src/lan_psn_auth.cpp \
		src/credentials.cpp src/storage_io.cpp src/app_log.cpp tests/test_lan_setup_routes.cpp \
		-o build/tests/test_lan_setup_routes
	@build/tests/test_lan_setup_routes
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/psn_account_exchange.cpp tests/test_psn_account_exchange.cpp -o build/tests/test_psn_account_exchange
	@build/tests/test_psn_account_exchange
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -pthread -Iinclude -Ithird_party \
		src/lan_account.cpp src/psn_account_exchange.cpp src/lan_psn_tokens.cpp src/lan_psn_auth.cpp \
		src/credentials.cpp src/lan_host_import.cpp src/lan_hosts.cpp src/storage_io.cpp \
		src/app_log.cpp tests/test_lan_account.cpp -o build/tests/test_lan_account
	@build/tests/test_lan_account
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_add_console.cpp src/lan_host_import.cpp src/lan_hosts.cpp src/storage_io.cpp \
		src/app_log.cpp tests/test_lan_add_console.cpp -o build/tests/test_lan_add_console
	@build/tests/test_lan_add_console

	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -isystem third_party \
		src/lan_settings.cpp src/storage_io.cpp tests/test_lan_settings.cpp -o build/tests/test_lan_settings
	@build/tests/test_lan_settings
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -isystem third_party/chiaki-cloud/lib/include \
		src/lan_quit_messages.cpp tests/test_lan_quit_messages.cpp -o build/tests/test_lan_quit_messages
	@build/tests/test_lan_quit_messages
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude \
		src/lan_hevc_colour.cpp tests/test_lan_hevc_colour.cpp -o build/tests/test_lan_hevc_colour
	@build/tests/test_lan_hevc_colour
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude \
		tests/test_video_frame_format.cpp -o build/tests/test_video_frame_format
	@build/tests/test_video_frame_format
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -isystem third_party \
		src/lan_console_target.cpp src/lan_hosts.cpp src/storage_io.cpp tests/test_lan_ps4.cpp \
		-o build/tests/test_lan_ps4
	@build/tests/test_lan_ps4
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude \
		src/lan_remote_log.cpp tests/test_lan_remote_log.cpp -o build/tests/test_lan_remote_log
	@build/tests/test_lan_remote_log
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude -Ithird_party \
		src/lan_psn_tokens.cpp src/lan_psn_auth.cpp src/credentials.cpp src/storage_io.cpp \
		tests/test_lan_psn_tokens.cpp -o build/tests/test_lan_psn_tokens
	@build/tests/test_lan_psn_tokens
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -Iinclude \
		src/lan_psn_log_filter.cpp tests/test_lan_psn_log_filter.cpp -o build/tests/test_lan_psn_log_filter
	@build/tests/test_lan_psn_log_filter
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -pthread -Iinclude -Ithird_party \
		src/lan_internet_play.cpp src/lan_psn_connect.cpp src/lan_psn_auth.cpp src/lan_psn_tokens.cpp \
		src/credentials.cpp src/storage_io.cpp src/app_log.cpp tests/test_lan_internet_play.cpp \
		-o build/tests/test_lan_internet_play
	@build/tests/test_lan_internet_play
	@$(HOST_CXX) -std=c++20 -O2 -Wall -Wextra -Werror -pthread -Iinclude -Ithird_party \
		src/lan_psn_dns.cpp src/lan_hosts.cpp src/storage_io.cpp tests/test_lan_psn_dns.cpp \
		-o build/tests/test_lan_psn_dns
	@build/tests/test_lan_psn_dns
	@$(CC) -std=c11 -O2 -Wall -Wextra -Werror -pthread -Isrc \
		src/ps5_receive_timeout.c tests/test_ps5_receive_timeout.c -o build/tests/test_ps5_receive_timeout
	@build/tests/test_ps5_receive_timeout
# Runs on the dev machine (needs node and python3; the build image has no node).
web-test:
	@node tests/web/add_console_page.test.mjs

allocator-test:
	@mkdir -p build/tests
	@$(CC) -std=c11 -O2 -Wall -Wextra -Werror -pthread \
		src/ps5_allocator.c third_party/tlsf/tlsf.c tests/test_ps5_allocator.c \
		-o build/tests/test_ps5_allocator
	@build/tests/test_ps5_allocator

deploy:
	@printf '%s\n' '==> [deploy] Building and publishing the selected app output over FTP'
	@bash tools/deploy.sh

undeploy:
	@printf '%s\n' '==> [undeploy] Removing staged development files for this title over FTP'
	@bash tools/deploy.sh undeploy

clean:
	@rm -rf build dist
