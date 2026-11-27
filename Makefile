# SPDX-License-Identifier: Apache-2.0
OMC_BIN ?= $(HOME)/canon/omega-mv/seed/out/omc
CC      := gcc
CFLAGS  ?= -O3 -mcpu=native -Wall -Wextra -Werror

.PHONY: all om c gate bench clean

all: om c

bin:
	mkdir -p bin

om: bin
	{ printf 'om2\n'; cat om/sha256.om om/actuary_core.om om/actuary_bench.om; } | $(OMC_BIN) > bin/actuary_bench.tmp && chmod +x bin/actuary_bench.tmp && mv -f bin/actuary_bench.tmp bin/actuary_bench
	{ printf 'om2\n'; cat om/sha256.om om/actuary_core.om om/actuary_gate.om; } | $(OMC_BIN) > bin/actuary_gate.tmp && chmod +x bin/actuary_gate.tmp && mv -f bin/actuary_gate.tmp bin/actuary_gate

c: bin
	$(CC) $(CFLAGS) -o bin/actuary_ref_c bench/actuary_ref.c

gate: om
	./bin/actuary_gate $(OMC_BIN)

bench: all
	./bin/actuary_bench
	./bin/actuary_ref_c
	python3 bench/actuary_ref.py --with-full --verify-sort

clean:
	rm -rf bin
