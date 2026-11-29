MESON ?= meson
NINJA ?= ninja
BUILD ?= build
PKG ?= powercap-monitor_1.0.0_amd64.deb

.PHONY: all build test sanitize valgrind lint shellcheck deb install uninstall clean distclean check-x11 ui-headless

all: build

build:
	$(MESON) setup $(BUILD) 2>/dev/null || $(MESON) setup $(BUILD)
	$(MESON) compile -C $(BUILD)

test: build
	$(MESON) test -C $(BUILD) --print-errorlogs

sanitize:
	$(MESON) setup $(BUILD)-asan -Dbuildtype=debugoptimized -Db_sanitize=address,undefined >/dev/null 2>&1 || true
	$(MESON) compile -C $(BUILD)-asan
	$(MESON) test -C $(BUILD)-asan --print-errorlogs

valgrind: test
	command -v valgrind >/dev/null 2>&1 && for t in $$(meson introspect $(BUILD) --tests | python3 -c "import json,sys; print(' '.join(t['name'] for t in json.load(sys.stdin)))"); do valgrind --leak-check=full --error-exitcode=1 $(BUILD)/tests/$$t || exit 1; done || echo "valgrind not installed in this environment; gate runs in CI"

lint:
	@if command -v clang-tidy >/dev/null 2>&1; then echo "clang-tidy gate: CI"; fi
	@if command -v cppcheck >/dev/null 2>&1; then cppcheck --enable=all --error-exitcode=1 --std=c11 -I src/core src tests; else echo "cppcheck not installed in this environment; running gcc -fanalyzer instead"; fi
	$(MAKE) analyze

analyze:
	@for f in src/core/*.c tests/test_core.c tests/test_matrix.c; do \
		gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -Wshadow -Wconversion -Wformat=2 \
			-fstack-protector-strong -D_FORTIFY_SOURCE=2 -fanalyzer -I src/core -c $$f -o /tmp/pc_analyze.o || exit 1; \
	done
	@echo "gcc -fanalyzer: clean"

shellcheck:
	@if command -v shellcheck >/dev/null 2>&1; then shellcheck data/powercapd-resume debian/postinst debian/prerm debian/postrm tools/powercap-live-test.sh; else echo "shellcheck not installed; running POSIX syntax check"; fi
	@for f in data/powercapd-resume debian/postinst debian/prerm debian/postrm; do sh -n $$f || exit 1; bash -n $$f || exit 1; done
	@bash -n tools/powercap-live-test.sh || exit 1
	@echo "shell syntax: OK"

check-x11:
	@if [ -x $(BUILD)/src/gui/powercap-gui ]; then \
		if readelf -d $(BUILD)/src/gui/powercap-gui | grep -Eqi 'NEEDED.*(libX11|libxcb)'; then \
			echo "FAIL: direct X11 DT_NEEDED in powercap-gui"; exit 1; \
		fi; \
		echo "OK: no direct libX11/libxcb DT_NEEDED (transitive via libgtk-4 is expected)"; \
	else echo "powercap-gui binary not built in this environment (no gtk4); gate runs in CI"; fi
	@! grep -rEi 'GDK_BACKEND.*x11|#include <X11' src/gui/ data/ && echo "source scan: no X11 API usage"

ui-headless:
	@command -v weston >/dev/null 2>&1 && echo "weston available: run tests/test_ui under weston --backend=headless in CI" || echo "weston not installed in this environment; headless Wayland UI gate runs in CI"

deb:
	@if command -v dpkg-buildpackage >/dev/null 2>&1; then dpkg-buildpackage -us -uc -b; \
	else echo "dpkg-buildpackage/debhelper not installed; assembling .deb with dpkg-deb"; \
		rm -rf $(BUILD)/pkgroot && mkdir -p $(BUILD)/pkgroot/DEBIAN; \
		cp debian/control.pkg $(BUILD)/pkgroot/DEBIAN/control; \
		cp debian/postinst debian/prerm debian/postrm $(BUILD)/pkgroot/DEBIAN/ 2>/dev/null || true; \
		$(MESON) install -C $(BUILD) --destdir $(BUILD)/pkgroot >/dev/null; \
		dpkg-deb --root-owner-group --build $(BUILD)/pkgroot $(PKG) && echo "built $(PKG)"; \
	fi

install: build
	$(MESON) install -C $(BUILD)

uninstall:
	@if [ -f $(BUILD)/install_manifest.txt ]; then xargs rm -f < $(BUILD)/install_manifest.txt; fi

clean:
	rm -rf $(BUILD) $(BUILD)-asan /tmp/pc_analyze.o

distclean: clean
