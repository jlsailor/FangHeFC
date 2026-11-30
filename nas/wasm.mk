CORE_DIR := src
WANT_32BPP := 1
HAVE_NTSC := 0
HAVE_HDPACK := 0
include Makefile.common
CFLAGS += -O2 -DNDEBUG $(COREDEFINES) $(INCFLAGS)
libfceumm.a: $(SOURCES_C:.c=.o)
	$(AR) rcs $@ $^
