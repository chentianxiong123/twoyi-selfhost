CC ?= cc
CFLAGS ?= -O2 -g -std=c11 -Wall -Wextra -Werror -pedantic
CPPFLAGS := -I.

.PHONY: all clean check
all: brokerd test_service test_client

brokerd: brokerd.c protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ brokerd.c

client.o: client.c client.h protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ client.c

test_service: test_service.c client.o client.h protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_service.c client.o

test_client: test_client.c client.o client.h protocol.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ test_client.c client.o

check: all
	set -eu; sock=$$(mktemp -u /tmp/agent-broker.XXXXXX.sock); log=$$(mktemp); \
	./brokerd "$$sock" 2>"$$log" & broker=$$!; \
	trap 'kill $$broker 2>/dev/null || true; wait $$broker 2>/dev/null || true; rm -f "$$sock" "$$log"' EXIT INT TERM; \
	for n in $$(seq 1 100); do test -S "$$sock" && break; sleep 0.01; done; \
	./test_service "$$sock" >service.out & service=$$!; \
	for n in $$(seq 1 100); do grep -q 'register service=agent.echo' "$$log" && break; sleep 0.01; done; \
	./test_client "$$sock"; wait $$service; grep -q BROKER_SERVICE_PASS service.out; \
	grep -q 'call id=' "$$log"; grep -q 'uid=' "$$log"; \
	cat service.out; echo BROKER_CHECK_PASS

clean:
	rm -f brokerd client.o test_service test_client service.out
