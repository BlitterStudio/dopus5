# Dopus5 commands makefile

###########################################################
# Enter debug=no on "Make" command line to disable debug output.
export debug
###########################################################
# Export arch to select the AROS architecture
export arch
# Export cpu to select OS3 CPU variant (currently only cpu=68000 is honoured;
# the default OS3 build targets 68020-60 with 68030 tuning).
export cpu
###########################################################
# Example Commands:

# make os4
# Compiles debug version of dopus5 components for OS4.

# make MOS debug=no
# Compiles normal (non-debug) version of dopus5 components for MorphOS.

# make OS3 release
# Compiles debug version of dopus5 components for OS3 & creates
# release archive.

# make os3-68000 debug=no
# Compiles normal version of dopus5 commands for plain 68000 OS3 systems.

# make x86_64-aros release debug=no
# Compiles normal version of dopus5 components for x86_64-AROS & creates
# release archive.
###########################################################
BUILD_TARGETS := dopusrt loaddb loaddopuslib viewfont
include ../../makefile.platform
###########################################################


.PHONY : all
all: $(BUILD_TARGETS)
	@echo " "

.PHONY : dopusrt
dopusrt:
	@echo " "
	@echo "================== dopusrt ================="
	@$(MAKE) --no-print-directory -C dopusrt -f makefile.$(PLATFORM) arch=$(arch)

.PHONY : loaddb
loaddb:
	@echo " "
	@echo "================== loaddb =================="
	@$(MAKE) --no-print-directory -C loadwb -f makefile.$(PLATFORM) arch=$(arch)

.PHONY : loaddopuslib
loaddopuslib:
	@echo " "
	@echo "=============== loaddopuslib ==============="
	@$(MAKE) --no-print-directory -C loaddopuslib -f makefile.$(PLATFORM) arch=$(arch)

.PHONY : viewfont
viewfont:
	@echo " "
	@echo "================= viewfont ================="
	@$(MAKE) --no-print-directory -C ViewFont -f makefile.$(PLATFORM) arch=$(arch)


###########################################################

.PHONY : clean
clean: clean-dopusrt clean-loaddb clean-loaddopuslib clean-viewfont
	@echo " "

.PHONY : clean-dopusrt
clean-dopusrt:
	@echo " "
	@echo "--------------- clean dopusrt --------------"
	@$(MAKE) --no-print-directory -C dopusrt -f makefile.$(PLATFORM) arch=$(arch) clean
	
.PHONY : clean-loaddb
clean-loaddb:
	@echo " "
	@echo "--------------- clean loaddb ---------------"
	@$(MAKE) --no-print-directory -C loadwb -f makefile.$(PLATFORM) arch=$(arch) clean

.PHONY : clean-loaddopuslib
clean-loaddopuslib:
	@echo " "
	@echo "------------- clean loaddopuslib -----------"
	@$(MAKE) --no-print-directory -C loaddopuslib -f makefile.$(PLATFORM) arch=$(arch) clean

.PHONY : clean-viewfont
clean-viewfont:
	@echo " "
	@echo "-------------- clean viewfont --------------"
	@$(MAKE) --no-print-directory -C ViewFont -f makefile.$(PLATFORM) arch=$(arch) clean


###########################################################


