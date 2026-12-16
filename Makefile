# Builds build/delta_bench. Needs g++ (C++17) and make; nothing else.

CFLAGS   ?= -O3 -march=native
CXXFLAGS ?= -O3 -march=native
CXXFLAGS += -std=c++17

INC = src fdelta third_party/lz4 third_party/xxhash \
      baselines/gdelta baselines/edelta baselines/ddelta \
      baselines/xdelta3 baselines/zdelta
CPPFLAGS += -DLZ4_MEMORY_USAGE=10 $(addprefix -I,$(INC))

SRCS = src/bench.cc src/encoders.cc \
       fdelta/fdelta.cc \
       third_party/lz4/lz4.c third_party/xxhash/xxhash.c \
       baselines/gdelta/gdelta.cpp \
       baselines/edelta/edelta.cc baselines/edelta/htable.cc baselines/edelta/util.cc \
       baselines/ddelta/ddelta.cc baselines/ddelta/spooky.cpp \
       baselines/xdelta3/xdelta3.c \
       $(addprefix baselines/zdelta/,adler32.c deflate.c infblock.c infcodes.c \
         inffast.c inflate.c inftrees.c infutil.c zd_mem.c trees.c zdelta.c zutil.c)

OBJS = $(patsubst %,build/%.o,$(SRCS))

build/delta_bench: $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $^

build/baselines/xdelta3/xdelta3.c.o: CPPFLAGS += -DREGRESSION_TEST=0 -DXD3_DEBUG=0 \
	-DSECONDARY_DJW=1 -DSECONDARY_FGK=1 -DXD3_MAIN=0

build/%.c.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(CPPFLAGS) -w -c $< -o $@

build/%.cc.o: %.cc
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -c $< -o $@

build/%.cpp.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -w -c $< -o $@

clean:
	rm -rf build

.PHONY: clean
