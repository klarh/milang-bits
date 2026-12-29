# milang-scene3d, the renderer scene3d-native starts: needs wgpu-native
# (https://github.com/gfx-rs/wgpu-native/releases: include/ and lib/) and
# GLFW 3.4 or newer.
#
#   make WGPU=/path/to/wgpu-native        # ./milang-scene3d
#   make install PREFIX=~/.local          # ~/.local/bin/milang-scene3d
#   make demo                             # build, then pick an example to run
#   make demo DEMO=spin MILANG=~/dev/milang/milang   (or ./demo.sh spin)
WGPU ?= /usr/local
PREFIX ?= /usr/local
MILANG ?= milang
DEMO ?=
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra
UNAME := $(shell uname -s)
GLFW_CFLAGS := $(shell pkg-config --cflags glfw3 2>/dev/null)
GLFW_LIBS := $(shell pkg-config --libs glfw3 2>/dev/null || echo -lglfw)
ifeq ($(UNAME),Darwin)
  SYS_LIBS := -framework Metal -framework QuartzCore -framework Cocoa -framework IOKit -lobjc
else
  SYS_LIBS := -lm -ldl -lpthread
endif

milang-scene3d: renderer.c
	$(CC) $(CFLAGS) -std=c11 -I$(WGPU)/include $(GLFW_CFLAGS) -o $@ renderer.c \
	  $(WGPU)/lib/libwgpu_native.a $(GLFW_LIBS) $(SYS_LIBS)

install: milang-scene3d
	install -d $(PREFIX)/bin && install -m 755 milang-scene3d $(PREFIX)/bin/

demo: milang-scene3d
	MILANG="$(MILANG)" WGPU="$(WGPU)" ./demo.sh $(DEMO)

clean:
	rm -f milang-scene3d

.PHONY: install demo clean
