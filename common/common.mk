# common.mk - Build rules shared by v1/, v2/ and v3/.
#
# A version Makefile sets VERSION, SERVER_SRCS and CLIENT_SRCS, lists any
# extra source directories in SRC_DIRS, then includes this file.
#
# Options:  make SAN=address,undefined   build with sanitizers
#           make SAN=thread              ThreadSanitizer (v2, v3)
#           make WERROR=1                treat warnings as errors

COMMON  := ../common
BUILD   := build

CC      ?= cc
CFLAGS  ?= -O2 -g
CFLAGS  += -std=c11 -pthread -Wall -Wextra -Wpedantic -Wshadow \
           -Wstrict-prototypes -Wmissing-prototypes -Wformat=2
CPPFLAGS += -D_XOPEN_SOURCE=700 -DSPOOL_VERSION=$(VERSION) -I$(COMMON) \
            -MMD -MP
LDFLAGS += -pthread

ifdef SAN
CFLAGS  += -fsanitize=$(SAN) -fno-omit-frame-pointer
LDFLAGS += -fsanitize=$(SAN)
endif
ifdef WERROR
CFLAGS  += -Werror
endif

vpath %.c . $(SRC_DIRS) $(COMMON)

objects = $(addprefix $(BUILD)/,$(notdir $(1:.c=.o)))
SERVER_OBJS := $(call objects,$(SERVER_SRCS))
CLIENT_OBJS := $(call objects,$(CLIENT_SRCS))

.PHONY: all clean distclean
all: server client

server: $(SERVER_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

client: $(CLIENT_OBJS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/%.o: %.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD):
	mkdir -p $@

clean:
	rm -rf $(BUILD) server client

distclean: clean
	rm -rf output

-include $(wildcard $(BUILD)/*.d)
