NASM ?= nasm
MKDIR ?= mkdir
RM ?= /bin/rm
PAGE_TABLE ?= 0x60000
PAGE_TABLE_BLOCKIO ?= 0x60000

BINDIR=bin
PRODUCTS=$(BINDIR)/StartX64_$(PAGE_TABLE).com $(BINDIR)/StartX64_$(PAGE_TABLE_BLOCKIO).com $(BINDIR)/EfiX64.com

all: X64

X64: $(PRODUCTS)

clean:
	$(RM) -f $(BINDIR)/*.com

$(BINDIR)/StartX64_$(PAGE_TABLE).com: start.nasm
	@$(MKDIR) -p bin
	$(NASM) -DPAGE_TABLE=$(PAGE_TABLE) -f bin -o $@ $<

$(BINDIR)/StartX64_$(PAGE_TABLE_BLOCKIO).com: start.nasm
	@$(MKDIR) -p bin
	$(NASM) -DPAGE_TABLE=$(PAGE_TABLE_BLOCKIO) -f bin -o $@ $<

$(BINDIR)/EfiX64.com: efi64.nasm
	@$(MKDIR) -p bin
	$(NASM) -f bin -o $@ $<
