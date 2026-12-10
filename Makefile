#---------------------------------------------------------------------------------
# OpenUI 3DS Native Renderer — Nintendo 3DS Homebrew Makefile (devkitARM)
# Builds openui3ds.3dsx for physical Nintendo 3DS hardware & Citra/Azahar emulators
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

#---------------------------------------------------------------------------------
# Target & SMDH Metadata (shown in Homebrew Launcher)
#---------------------------------------------------------------------------------
TARGET          := openui3ds
BUILD           := build_3ds
SOURCES         := src/openui src/openui3ds app
INCLUDES        := include .

APP_TITLE       := OpenUI 3DS
APP_DESCRIPTION := Native OpenUI Lang 1.0 Generative UI Renderer for Nintendo 3DS
APP_AUTHOR      := OpenUI 3DS Contributors

#---------------------------------------------------------------------------------
# Compiler & Linker Flags
#---------------------------------------------------------------------------------
ARCH            := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS          := -g -Wall -Wextra -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS          += $(INCLUDE) -D__3DS__
CXXFLAGS        := $(CFLAGS) -fno-rtti -Wno-psabi -std=gnu++17

ASFLAGS         := -g $(ARCH)
LDFLAGS         := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS            := -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lctru -lz -lm

LIBDIRS         := $(CTRULIB) $(PORTLIBS)

#---------------------------------------------------------------------------------
# Build Rules
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export LD       := $(CXX)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES        := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
# Exclude desktop SDL2 backend on 3DS hardware builds
CPPFILES        := $(filter-out sdl2_canvas.cpp,$(CPPFILES))

export OFILES_SRC := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export OFILES     := $(OFILES_SRC)
export INCLUDE    := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                     $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                     -I$(CURDIR)/$(BUILD)
export LIBPATHS   := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS  := $(OUTPUT).smdh
export _3DSXFLAGS := --smdh=$(CURDIR)/$(TARGET).smdh

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo Cleaning $(BUILD)...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).3dsx: $(OUTPUT).elf $(_3DSXDEPS)
$(OUTPUT).elf:  $(OFILES)

-include $(DEPENDS)

endif
