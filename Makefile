# cleancut - clean duplicate, truncated and partial files from downloads
#
# Overridable knobs:
#   make CC=clang KCFLAGS=-Werror PREFIX=/usr/local
#
# `CFLAGS ?=` keeps any CFLAGS coming from the environment (e.g. the
# hardened flags dpkg-buildpackage exports) and appends the required ones.

VERSION := $(shell cat VERSION 2>/dev/null || echo 0.0.0-dev)

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
MANDIR ?= $(PREFIX)/share/man

CPPFLAGS += -D_GNU_SOURCE -DVERSION=\"$(VERSION)\"
CFLAGS   ?= -O2 -g
CFLAGS   += -std=c11 -Wall -Wextra -Wpedantic $(KCFLAGS)
LDFLAGS  ?=
LDLIBS   ?=

BIN  := cleancut
SRCS := src/main.c src/scan.c src/sha256.c src/trash.c src/util.c
OBJS := $(SRCS:.c=.o)
DEPS := $(OBJS:.o=.d)

DOCKER_IMAGE ?= cleancut-deb-builder

.PHONY: all install uninstall test clean dist deb docker-deb

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

-include $(DEPS)

install: $(BIN)
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(MANDIR)/man1
	install -m 0755 $(BIN) $(DESTDIR)$(BINDIR)/$(BIN)
	install -m 0644 cleancut.1 $(DESTDIR)$(MANDIR)/man1/cleancut.1

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(BIN) $(DESTDIR)$(MANDIR)/man1/cleancut.1

test: $(BIN)
	BIN=$(CURDIR)/$(BIN) tests/run_tests.sh

clean:
	rm -f $(OBJS) $(DEPS) $(BIN)

dist:
	@if [ ! -d .git ]; then \
		echo "error: 'make dist' needs a git repository (it is used by the release workflow)"; \
		exit 1; \
	fi
	git archive --format=tar.gz --prefix=cleancut-$(VERSION)/ \
		-o cleancut-$(VERSION).tar.gz HEAD

deb:
	dpkg-buildpackage -us -uc -b

# Build the amd64 + arm64 .deb packages in pinned Ubuntu 24.04 containers
# (arm64 through Docker's qemu emulation) and drop them, plus a combined
# sha256sums file, into dist/. No build dependencies needed on the host.
# The arm64 build requires binfmt/qemu support; register it once with:
#   docker run --privileged --rm tonistiigi/binfmt --install arm64
docker-deb:
	mkdir -p dist
	docker build -t $(DOCKER_IMAGE):amd64 -f docker/deb-builder.Dockerfile docker
	docker build --platform linux/arm64 -t $(DOCKER_IMAGE):arm64 \
		-f docker/deb-builder.Dockerfile docker
	docker run --rm \
		-e HOST_UID=$(shell id -u) -e HOST_GID=$(shell id -g) \
		-v $(CURDIR):/src:ro -v $(CURDIR)/dist:/out \
		$(DOCKER_IMAGE):amd64 sh /src/docker/build-debs.sh
	docker run --rm --platform linux/arm64 \
		-e HOST_UID=$(shell id -u) -e HOST_GID=$(shell id -g) \
		-v $(CURDIR):/src:ro -v $(CURDIR)/dist:/out \
		$(DOCKER_IMAGE):arm64 sh /src/docker/build-debs.sh
	cd dist && sha256sum cleancut_$(VERSION)_amd64.deb cleancut_$(VERSION)_arm64.deb \
		> cleancut-$(VERSION)-sha256sums.txt
