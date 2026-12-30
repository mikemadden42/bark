# bark — convenience targets around the blood toolchain.
# The build itself is `blood build`; this file only orders the steps.

BLOOD   ?= blood
PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DESTDIR ?=

SOURCES := package.blood $(wildcard src/*.blood) $(wildcard native/*.c)

.PHONY: all typecheck lint test compat check install install-shell uninstall clean

all: bark

bark: $(SOURCES)
	$(BLOOD) build -o bark
	@touch bark

typecheck:
	$(BLOOD) check

lint:
	$(BLOOD) lint

test:
	$(BLOOD) test

compat: bark
	tests/compat.sh

check: typecheck lint bark test compat

install: bark
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 bark $(DESTDIR)$(BINDIR)/bark

# Separate from install because it edits a system file (needs sudo).
install-shell: install
	grep -qx '$(BINDIR)/bark' /etc/shells || echo '$(BINDIR)/bark' >> /etc/shells

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/bark

clean:
	rm -f bark
	rm -rf .blood
