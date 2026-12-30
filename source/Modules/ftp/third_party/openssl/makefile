# Builds a static libcrypto for AROS ABIv1, for SDKs that do not have one.
# ../../makefile.aros calls this and passes the compiler.

OPENSSL_VERSION := 4.1.1
OPENSSL_URL := https://github.com/openssl/openssl/releases/download/openssl-$(OPENSSL_VERSION)/openssl-$(OPENSSL_VERSION).tar.gz
OPENSSL_SHA256 := cb6a1080edd2f71fd0cf785d57df479fe67998aa166151f407cb50e50db8fc62

# The AROS port, from AROS contrib.
PORT_URL := https://raw.githubusercontent.com/aros-development-team/contrib/ae57ac530e8995054da1a935f5e6918f8ab705c6/development/libs/openssl/openssl-4.0.1-aros.diff
PORT_SHA256 := 31b1c9f2f654eef4d2b828cb58cd9517ea3936b65ae678d0fa8200d1ab69b578

TARGET ?= x86_64-aros-v1
OPENSSL_ARCH ?= $(firstword $(subst -, ,$(TARGET)))
ifeq ($(origin CC),default)
CC := $(OPENSSL_ARCH)-aros-gcc
endif
ifeq ($(origin AR),default)
AR := $(OPENSSL_ARCH)-aros-ar
endif
RANLIB ?= $(OPENSSL_ARCH)-aros-ranlib
TARGET_CFLAGS ?= -O2

# Keep our command-line variables out of OpenSSL's own makefile.
MAKEOVERRIDES :=

BUILD_DIR := build/$(TARGET)
DOWNLOAD_DIR := $(BUILD_DIR)/download
SRC_DIR := $(BUILD_DIR)/src/openssl-$(OPENSSL_VERSION)
TARBALL := $(DOWNLOAD_DIR)/openssl-$(OPENSSL_VERSION).tar.gz
PORT_DIFF := $(DOWNLOAD_DIR)/openssl-aros.diff
LIB := $(BUILD_DIR)/lib/libcrypto.a

.PHONY: all cleanall

all: $(LIB)

$(LIB): $(SRC_DIR)/.configured
	$(MAKE) -s -C $(SRC_DIR) build_generated
	$(MAKE) -s -C $(SRC_DIR) libcrypto.a
	@mkdir -p $(BUILD_DIR)/lib $(BUILD_DIR)/include
	cp -R $(SRC_DIR)/include/openssl $(BUILD_DIR)/include/
	cp $(SRC_DIR)/LICENSE.txt $(BUILD_DIR)/openssl-LICENSE.txt
	cp $(SRC_DIR)/libcrypto.a $@

$(SRC_DIR)/.configured: $(TARBALL) $(PORT_DIFF)
	rm -rf $(SRC_DIR)
	@mkdir -p $(BUILD_DIR)/src
	tar -xzf $(TARBALL) -C $(BUILD_DIR)/src
	@# OpenSSL 4.1 dropped the GCC 2 check from a context line of the port.
	sed '/^ #if defined(__GNUC__) .*defined(__ELF__) .*defined(__hpux)$$/s/ __GNUC__ >= 2 &&//' $(PORT_DIFF) | \
		patch -d $(SRC_DIR) --batch --fuzz=0 -p1
	cd $(SRC_DIR) && AROS_CC="$(CC)" AROS_CFLAGS="$(TARGET_CFLAGS)" \
		AROS_RANLIB="$(RANLIB)" AR="$(AR)" \
		./Configure aros-$(OPENSSL_ARCH)-buildsys --libdir=lib \
		threads no-asm no-shared no-tests no-apps
	touch $@

# $(call fetch,url,sha256): a file with a wrong checksum is not kept.
define fetch
@mkdir -p $(@D)
curl -fL --retry 3 -o $@.part $(1)
echo "$(2)  $@.part" | sha256sum -c -
mv $@.part $@
endef

$(TARBALL):
	$(call fetch,$(OPENSSL_URL),$(OPENSSL_SHA256))

$(PORT_DIFF):
	$(call fetch,$(PORT_URL),$(PORT_SHA256))

cleanall:
	rm -rf $(BUILD_DIR)
