# iec104/examples altindaki ornekleri modem kaynaklari olmadan, log kapali ve siki uyari secenekleriyle derler
# ve calistirir. Ornekler cikti yazmaz; kendi beklentilerini denetler ve basarisizlikta sifirdan farkli cikis
# kodu doner (application: beklenmeyen ilk adimin sira numarasi).
CC       = gcc
LIB      = ../../../iec104
BUILD    = build
CFLAGS   = -std=c11 -pedantic -Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion -Wformat=2 -I$(LIB)
LIB_SRC  = $(LIB)/iec104.c $(LIB)/iec104_session.c $(LIB)/iec104_frame.c $(LIB)/iec104_asdu_builder.c

.PHONY: run clean

run:
	mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(LIB)/examples/minimal.c $(LIB_SRC) $(LIB)/iec104_port.c -o $(BUILD)/minimal
	./$(BUILD)/minimal
	@echo minimal: PASS
	$(CC) $(CFLAGS) $(LIB)/examples/application.c $(LIB_SRC) -o $(BUILD)/application
	./$(BUILD)/application
	@echo application: PASS

clean:
	rm -rf $(BUILD)
