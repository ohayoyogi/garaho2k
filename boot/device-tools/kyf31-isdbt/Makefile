# kyf31-isdbt: build natively in the trixie (armhf) root.
CFLAGS ?= -O2
CFLAGS += -Wall
# FCI's code as is: its own style triggers these.
VENDOR_CFLAGS = -Wno-unused-variable -Wno-unused-but-set-variable -Wno-pointer-sign

VENDOR = bbm.c fc8180_bb.c fc8180_tun.c fci_tun.c fci_hpi.c fc8180_isr.c
OBJS = main.o hal_spidev.o arib.o sdt.o $(VENDOR:%.c=vendor/%.o)

kyf31-isdbt: $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS)

vendor/%.o: vendor/%.c
	$(CC) $(CFLAGS) $(VENDOR_CFLAGS) -c -o $@ $<

clean:
	rm -f kyf31-isdbt tests/test-names $(OBJS)

tests/test-names: tests/test-names.c arib.c sdt.c
	$(CC) $(CFLAGS) -o $@ $^

check: tests/test-names
	tests/test-names
