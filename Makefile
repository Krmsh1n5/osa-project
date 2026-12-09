# Builds every version: make, make test, make clean, make distclean.
VERSIONS := v1 v2 v3

.PHONY: all test clean distclean $(VERSIONS)

all: $(VERSIONS)

$(VERSIONS):
	$(MAKE) -C $@

test: all
	./tests/run_all.sh

clean distclean:
	for v in $(VERSIONS); do $(MAKE) -C $$v $@ || exit 1; done
