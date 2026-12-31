# =============================================================================
# SENTRYps3 - Makefile (PSL1GHT v2 + Tiny3D + libfont3d + FreeType2 + json-c)
# Alvo: PlayStation 3 (Cell BE PPU Big-Endian + RSX GPU) - HEN / CFW (.pkg)
# =============================================================================

.SUFFIXES:

ifeq ($(strip $(PSL1GHT)),)
$(error "PSL1GHT nao definido no ambiente. Exemplo: export PSL1GHT=/ps3dev")
endif

include $(PSL1GHT)/ppu_rules

# -----------------------------------------------------------------------------
# Metadados do Aplicativo / Versionamento / PKG (XMB)
# -----------------------------------------------------------------------------
VERSION     := 1.7.5.1
SFO_VER     := 01.75
TARGET      := SENTRYps3
PKG_VERSIONED := $(TARGET)_v$(VERSION).pkg
TITLE       := SENTRYps3 v$(VERSION)
APPID       := SNTR00001
CONTENTID   := UP0001-$(APPID)_00-0000000000000000
PKGFILES    := pkg

# -----------------------------------------------------------------------------
# Estrutura de Diretorios
# -----------------------------------------------------------------------------
BUILD       := build
SOURCES     := source
DATA        := data
INCLUDES    := include third_party/miniz third_party/stb third_party/libwebp/include third_party/libdav1d/include third_party/dr_libs third_party/ps3ntfs/include

# -----------------------------------------------------------------------------
# Portlibs (Tiny3D, libfont3d, FreeType2, json-c, zlib)
# -----------------------------------------------------------------------------
PORTLIBS    ?= $(PS3DEV)/portlibs/ppu
LIBDIRS     := $(PORTLIBS)

# -----------------------------------------------------------------------------
# Flags de Arquitetura PowerPC Cell BE (Big-Endian) e Bibliotecas Single-Header
# -----------------------------------------------------------------------------
ARCH_DEFINES := \
	-DSENTRY_VERSION_STR=\"v$(VERSION)\" \
	-DPS3_BIG_ENDIAN=1 \
	-DMINIZ_LITTLE_ENDIAN=0 \
	-DMINIZ_USE_UNALIGNED_LOADS_AND_STORES=0 \
	-DMINIZ_NO_STDIO \
	-DMINIZ_NO_TIME \
	-DMINIZ_NO_DEFLATE_APIS \
	-DMINIZ_NO_ZLIB_APIS \
	-DSTBI_NO_STDIO \
	-DSTBI_NO_SIMD \
	-DSTBI_ONLY_JPEG \
	-DSTBI_ONLY_PNG \
	-DSTBI_ONLY_BMP \
	-DSTBI_ONLY_GIF

# -----------------------------------------------------------------------------
# Flags de Compilacao e Linkagem
# -----------------------------------------------------------------------------
CFLAGS      := -g -O2 -std=gnu99 -Wall -Wextra -mcpu=cell $(MACHDEP) $(INCLUDE) $(ARCH_DEFINES)
CXXFLAGS    := -g -O2 -Wall -Wextra -mcpu=cell $(MACHDEP) $(INCLUDE) $(ARCH_DEFINES)
ASFLAGS     := $(MACHDEP)
LDFLAGS     := $(MACHDEP) -Wl,-Map,$(notdir $@).map

# Ordem de linkagem critica para bibliotecas estaticas no PSL1GHT:
# libfont3d -> tiny3d -> freetype/png/jpeg/z -> json-c -> jpgdec/pngdec (SPU) -> rsx/gcm -> io/sysutil/lv2 -> math
LIBS        := -lfont3d -ltiny3d -lfreetype -lpng -ljpeg ../third_party/libwebp/libwebpdecoder.a ../third_party/libdav1d/libdav1d.a ../third_party/ps3ntfs/libntfs_ext.a ../third_party/ps3ntfs/libfatfs.a -lz -ljson-c -lsmb2 -ljpgdec -lpngdec -lnet -laudio -lrsx -lgcm_sys -lio -lsysutil -lsysmodule -lrt -llv2 -lm

ifeq ($(strip $(CPPFILES)),)
	export LD := $(CC)
else
	export LD := $(CXX)
endif

# -----------------------------------------------------------------------------
# Coleta automatica de fontes, dados binarios (data/font.ttf -> bin2s) e objetos
# -----------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
                   $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)
export ICON0    := $(CURDIR)/$(PKGFILES)/ICON0.PNG

CFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES        := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))
BINFILES        := dxt1_spu.bin $(filter-out dxt1_spu.bin,$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*))))

export OFILES   := $(addsuffix .o,$(BINFILES)) \
                   $(CPPFILES:.cpp=.o) \
                   $(CFILES:.c=.o) \
                   $(SFILES:.S=.o)

export INCLUDE  := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include -I$(dir)/include/freetype2) \
                   $(LIBPSL1GHT_INC) \
                   -I$(CURDIR)/$(BUILD)

export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib) \
                   $(LIBPSL1GHT_LIB)

export BUILDFILE := $(CURDIR)/Makefile

.PHONY: $(BUILD) clean all pkg

all: $(DATA)/dxt1_spu.bin $(BUILD)

$(DATA)/dxt1_spu.bin: spu/dxt1_spu.c
	@echo "[SPU-CC] $<"
	@spu-gcc -O2 -Wall -Wextra -I$(PSL1GHT)/spu/include $< -L$(PSL1GHT)/spu/lib -lspudma -lsputhread -o $@

$(BUILD): $(DATA)/dxt1_spu.bin
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(BUILDFILE)

pkg: all
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(BUILDFILE) pkg_build

clean:
	@echo "[CLEAN] Removendo artefatos de build..."
	@rm -fr $(BUILD) $(DATA)/dxt1_spu.bin $(DATA)/dxt1_spu.elf $(TARGET).elf $(TARGET).self EBOOT.BIN $(TARGET).pkg $(TARGET).map

else

DEPENDS := $(OFILES:.o=.d)

.PHONY: all pkg_build

all: $(OUTPUT).self EBOOT.BIN

third_party_impl.o: third_party_impl.c
	@echo "[CC-3P] $<"
	@$(CC) -MMD -MP -MF $(DEPSDIR)/$*.d $(CFLAGS) -Wno-unused-function -Wno-unused-parameter -Wno-sign-compare -Wno-missing-field-initializers -c $< -o $@

spu_dxt1.o: dxt1_spu.bin.o

%.bin.o: %.bin
	@echo "[BIN2S] $(notdir $<)"
	@$(bin2o)

EBOOT.BIN: $(OUTPUT).elf
	@echo "[SELF] Gerando EBOOT.BIN (STRIP + SPRX + NPDRM para HEN/CFW)..."
	@$(STRIP) $(OUTPUT).elf -o $(CURDIR)/$(TARGET).stripped.elf
	@$(SPRX) $(CURDIR)/$(TARGET).stripped.elf
	@$(SELF_NPDRM) $(CURDIR)/$(TARGET).stripped.elf $(CURDIR)/../EBOOT.BIN $(CONTENTID)

pkg_build: EBOOT.BIN
	@echo "[PKG] Empacotando $(PKG_VERSIONED) ($(APPID) / $(SFO_VER))..."
	@mkdir -p $(CURDIR)/pkg_stage/USRDIR
	@cp -f $(CURDIR)/../EBOOT.BIN $(CURDIR)/pkg_stage/USRDIR/EBOOT.BIN
	@if [ -d "$(CURDIR)/../$(PKGFILES)" ]; then cp -rf $(CURDIR)/../$(PKGFILES)/* $(CURDIR)/pkg_stage/ 2>/dev/null || true; fi
	@sed -e 's/01\.00/$(SFO_VER)/g' $(SFOXML) > $(CURDIR)/sfo_ver.xml
	@$(SFO) --title "$(TITLE)" --appid "$(APPID)" -f $(CURDIR)/sfo_ver.xml $(CURDIR)/pkg_stage/PARAM.SFO
	@cp -f $(CURDIR)/pkg_stage/PARAM.SFO $(CURDIR)/../PARAM.SFO
	@$(PKG) --contentid $(CONTENTID) $(CURDIR)/pkg_stage/ $(CURDIR)/../$(PKG_VERSIONED)
	@if command -v $(PACKAGE_FINALIZE) >/dev/null 2>&1; then $(PACKAGE_FINALIZE) $(CURDIR)/../$(PKG_VERSIONED); fi
	@cp -f $(CURDIR)/../$(PKG_VERSIONED) $(CURDIR)/../$(TARGET).pkg
	@echo "[PKG] Pronto: $(PKG_VERSIONED) (e alias $(TARGET).pkg)"

$(OUTPUT).elf: $(OFILES)

-include $(DEPENDS)

endif
