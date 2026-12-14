CC ?= gcc

CLI_SRC ?= src/cli.c
MMU_SRC ?= $(if $(wildcard src/mmu.c),src/mmu.c,tests/mmu_stub.c)
GUI_MEM_SRC := $(wildcard gui/gui_mem.c)
GUI_MEM_HDR := $(wildcard gui/gui_mem.h)
MMU_HDR := $(wildcard include/mmu.h)

CFLAGS ?= -std=c11 -O2 -Wall -Wextra -pthread

RAYLIB_CFLAGS := $(shell pkg-config --cflags raylib)
RAYLIB_LIBS := $(shell pkg-config --libs raylib)

GUI_SRC = gui/gui_main.c \
          gui/gui.c \
          gui/gui_style.c \
          gui/gui_data.c \
          gui/gui_gantt.c \
          $(GUI_MEM_SRC)

SRC = $(GUI_SRC) $(CLI_SRC) src/scheduler.c $(MMU_SRC)

OUT = gui/simulador_gui

.PHONY: all clean

all: $(OUT)

$(OUT): $(SRC) gui/gui.h gui/gui_style.h gui/gui_data.h gui/gui_gantt.h $(GUI_MEM_HDR) include/os_core.h include/scheduler.h $(MMU_HDR)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) $(SRC) -o $(OUT) $(RAYLIB_LIBS) -lm

clean:
	rm -f $(OUT) $(OUT).exe
