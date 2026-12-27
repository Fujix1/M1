# Windows cmd.exe, GNU Make and Zig 0.14.1
include makefile.dll
DIR := build
DIRS := $(DIR) $(addprefix $(DIR)/,boards cpu sound mpeg zlib expat)
$(filter-out $(DIR),$(DIRS)): | $(DIR)
$(DIRS):
	@if not exist "$(subst /,\,$@)" mkdir "$(subst /,\,$@)"
OUT = $(addprefix $(DIR)/,$(OBJS))
$(OUT): $(wildcard *.h */*.h) makefile.dll | $(DIRS)
ZCC = zig cc -target x86-windows-gnu
FLAGS = $(filter-out -O3 -g3,$(CFLAGS)) -O1 -fcommon -w
$(DIR)/%.o: %.c
	@$(ZCC) $(FLAGS) -std=gnu89 $< -o $@
$(DIR)/%.o: %.cpp
	@$(ZCC) $(FLAGS) -std=gnu++98 $< -o $@
.DEFAULT_GOAL := $(DIR)/m1.dll
$(DIR)/m1.dll: $(OUT)
	@$(ZCC) -shared -o $@ $^ -ldsound -ldxguid -Wl,--export-all-symbols



.PHONY: check
check: build/m1.dll
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File check-win32.ps1
