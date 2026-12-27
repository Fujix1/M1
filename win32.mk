# Windows cmd.exe, GNU Make and Zig 0.14.1
include makefile.dll
DIR := build
DIRS := $(DIR) $(addprefix $(DIR)/,boards cpu sound mpeg zlib expat legacy)
$(filter-out $(DIR),$(DIRS)): | $(DIR)
$(DIRS):
	@if not exist "$(subst /,\,$@)" mkdir "$(subst /,\,$@)"
CORE ?= ymfm
ifeq ($(CORE),ymfm)
YMFM := sound/ym2151_ymfm.o sound/opl_ymfm.o ymfm_opm.o ymfm_opl.o ymfm_pcm.o ymfm_adpcm.o
REPLACED := sound/ym2151.o sound/fmopl.o sound/ym2413.o sound/ymf262.o sound/ymf278b.o
OPL_INTERFACES := 3812intf 2413intf 262intf
REPLACED += $(addprefix sound/,$(addsuffix .o,$(OPL_INTERFACES))) boards/brd_fuuki32.o
OBJS := $(filter-out $(REPLACED),$(OBJS)) $(YMFM) $(addsuffix _ymfm.o,$(OPL_INTERFACES)) fuuki32_ymfm.o
LINK = zig c++ -target x86-windows-gnu -O2
DLL = $(DIR)/m1.dll
else ifeq ($(CORE),legacy)
LINK = $(ZCC)
DLL = $(DIR)/legacy/m1.dll

else
$(error CORE must be ymfm or legacy)
endif
OUT = $(addprefix $(DIR)/,$(OBJS))
$(OUT): $(wildcard *.h */*.h) makefile.dll | $(DIRS)
ZCC = zig cc -target x86-windows-gnu
FLAGS = $(filter-out -O3 -g3,$(CFLAGS)) -O1 -fcommon -w
ifeq ($(CORE),ymfm)
$(DIR)/fuuki32_ymfm.o: boards/brd_fuuki32.cpp
	@$(ZCC) $(FLAGS) -std=gnu++98 -DM1_YMFM_OPL $< -o $@
$(addprefix $(DIR)/,$(addsuffix _ymfm.o,$(OPL_INTERFACES))): $(DIR)/%_ymfm.o: sound/%.c
	@$(ZCC) $(FLAGS) -std=gnu89 -DM1_YMFM_OPL $< -o $@
$(addprefix $(DIR)/,$(YMFM)): $(DIR)/%.o: %.cpp $(wildcard third_party/ymfm/*.h third_party/ymfm/*.ipp)
	@$(LINK) $(FLAGS) -Ithird_party/ymfm -DWIN32=1 -std=c++17 -O2 $< -o $@
vpath ymfm_%.cpp third_party/ymfm
endif
$(DIR)/%.o: %.c
	@$(ZCC) $(FLAGS) -std=gnu89 $< -o $@
$(DIR)/%.o: %.cpp
	@$(ZCC) $(FLAGS) -std=gnu++98 $< -o $@
.DEFAULT_GOAL := $(DLL)
$(DLL): $(OUT)
	@$(LINK) -shared -o $@ $^ -ldsound -ldxguid -Wl,--export-all-symbols



.PHONY: check
check: $(DLL)
	powershell.exe -NoProfile -ExecutionPolicy Bypass -File check-win32.ps1 $(DLL)

ifeq ($(CORE),ymfm)
.PHONY: compare
compare: check test-opl-extended test-snk
	@$(MAKE) -f win32.mk CORE=legacy check test-opl-extended
	@$(ZCC) -UNDEBUG tests/ym2151_levels.c -o build/levels.exe
	@build\levels.exe
	@$(ZCC) $(FLAGS) -UNDEBUG -std=gnu99 tests/ym2151_timer.c -o build/test_timer.o
	@$(LINK) build/test_timer.o build/timer.o build/ymfm_opm.o build/sound/ym2151_ymfm.o -o build/test_timer.exe
	@build\test_timer.exe
	@$(ZCC) -UNDEBUG tests/opl.c -o build/test_opl.exe
	@build\test_opl.exe
endif

ifeq ($(CORE),ymfm)
.PHONY: test-opl-extended
test-opl-extended: $(DLL)
	@$(ZCC) $(FLAGS) -UNDEBUG -std=gnu99 -DMODERN tests/opl_extended.c -o build/test_extended.o
	@$(LINK) build/test_extended.o build/timer.o build/sound/opl_ymfm.o build/ymfm_opl.o build/ymfm_pcm.o build/ymfm_adpcm.o -o build/test_extended.exe
	@build\test_extended.exe
endif

ifeq ($(CORE),legacy)
.PHONY: test-opl-extended
test-opl-extended: $(DLL)
	@$(ZCC) $(FLAGS) -UNDEBUG -std=gnu99 tests/opl_extended.c -o build/legacy/test_extended.o
	@$(ZCC) build/legacy/test_extended.o build/timer.o build/sound/ym2413.o build/sound/ymf262.o build/sound/ymf278b.o build/sound/fmopl.o build/sound/ymdeltat.o build/state.o -o build/legacy/test_extended.exe
	@build\legacy\test_extended.exe
endif

.PHONY: test-snk
test-snk: $(DIR)/sound/streams.o
	@$(ZCC) $(FLAGS) -UNDEBUG -std=gnu++98 tests/snk_mixer.cpp -o build/test_snk.o
	@$(ZCC) build/test_snk.o build/sound/streams.o -o build/test_snk.exe
	@build\test_snk.exe
