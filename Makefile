# WinSpeech engine - portable C89 reimplementation
CC       ?= cc
CFLAGS   ?= -O2
STDFLAGS  = -std=c89 -pedantic -Wall -Wextra
CPPFLAGS += -Iinclude -Isrc
AR       ?= ar

SRC = src/wsp_engine.c src/wsp_text.c src/wsp_lts.c src/wsp_data.c \
      $(sort $(wildcard src/wsp_d[0-9][0-9].c))
OBJ = $(SRC:.c=.o)

all: libwsp.a wspsay regress

%.o: %.c
	$(CC) $(CPPFLAGS) $(STDFLAGS) $(CFLAGS) -c -o $@ $<

$(OBJ): include/wsp.h src/wsp_engine.h src/wsp_internal.h src/wsp_data.h

libwsp.a: $(OBJ)
	$(AR) rcs $@ $(OBJ)

wspsay: examples/wspsay.c libwsp.a
	$(CC) $(CPPFLAGS) $(STDFLAGS) $(CFLAGS) -o $@ examples/wspsay.c libwsp.a

regress: test/regress.c libwsp.a
	$(CC) $(CPPFLAGS) $(STDFLAGS) $(CFLAGS) -o $@ test/regress.c libwsp.a

check: regress
	./regress test/golden.txt

clean:
	rm -f $(OBJ) libwsp.a wspsay regress

.PHONY: all check clean
