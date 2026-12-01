# Campus Print Spooler - build every version.
#
#   make            build v1/, v2/ and v3/ (each gets ./server and ./client)
#   make test       build, then run the test suite of every version
#   make clean      remove binaries and objects
#   make distclean  also remove the printed copies (output/)

VERSIONS := v1 v2 v3

.PHONY: all test clean distclean $(VERSIONS)

all: $(VERSIONS)

$(VERSIONS):
	$(MAKE) -C $@

test: all
	./tests/run_all.sh

clean distclean:
	for v in $(VERSIONS); do $(MAKE) -C $$v $@ || exit 1; done
