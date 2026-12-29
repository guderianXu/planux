CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2
LDFLAGS ?=
CFLAGS += -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror

COMMANDS = ls cp cat mkdir rm pwd echo printf touch uname sleep true false suspend hibernate doctor poweroff reboot
OBJECTS = commands.o common.o ls.o cp.o rm.o misc.o power.o doctor.o

.PHONY: all clean install
all: planux-cmd planux-bench sh init planux-logd planux-powerd wifi planux-dhcp-hook

planux-bench: bench.o power.o
	$(CC) $(LDFLAGS) -o $@ $^

planux-cmd: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $(OBJECTS)

planux-xdg: xdg.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $$($(PKG_CONFIG) --cflags --libs gio-unix-2.0)

sh: sh.o
	$(CC) $(LDFLAGS) -o $@ sh.o

init: init.o power.o proxy.o
	$(CC) $(LDFLAGS) -o $@ init.o power.o proxy.o

planux-logd: logd.o
	$(CC) $(LDFLAGS) -o $@ $^

planux-powerd: powerd.o power.o
	$(CC) $(LDFLAGS) -o $@ powerd.o power.o

wifi: wifi.o
	$(CC) $(LDFLAGS) -o $@ wifi.o -lcrypto

planux-dhcp-hook: dhcp-hook.o
	$(CC) $(LDFLAGS) -o $@ dhcp-hook.o

init.o misc.o powerd.o power.o doctor.o bench.o: power.h
power.o: hibernate.h lid-wake.h lid-devices.h
powerd.o: desktop-account.h sleep-peer.h idle-epp.h idle-placement.h
commands.o doctor.o: common.h
init.o proxy.o: proxy.h
proxy.o: power.h

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

install: all
	install -D -m 0755 planux-cmd "$(DESTDIR)/bin/planux-cmd"
	install -D -m 0755 planux-bench "$(DESTDIR)/bin/planux-bench"
	install -D -m 0755 sh "$(DESTDIR)/bin/planux-sh"
	install -D -m 0755 init "$(DESTDIR)/sbin/init"
	install -D -m 0755 planux-logd "$(DESTDIR)/sbin/planux-logd"
	install -D -m 0755 planux-powerd "$(DESTDIR)/sbin/planux-powerd"
	install -D -m 0755 wifi "$(DESTDIR)/sbin/wifi"
	install -D -m 0755 planux-dhcp-hook "$(DESTDIR)/sbin/planux-dhcp-hook"
	@for name in $(COMMANDS); do \
		case "$$name" in suspend|hibernate|poweroff|reboot) ln -sf ../bin/planux-cmd "$(DESTDIR)/sbin/$$name" ;; \
		*) ln -sf planux-cmd "$(DESTDIR)/bin/$$name" ;; \
		esac; \
	done

clean:
	rm -f *.o planux-cmd planux-xdg planux-bench sh init planux-logd planux-powerd wifi planux-dhcp-hook
