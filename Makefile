CXX ?= c++
PYTHON ?= python3
BUILD ?= build
EXE ?= parallax
ARCH ?=
# The embedded data is generated from the rules of chess at build time.
# FOUR=0 also supports cross builds without a host compiler or .incbin.
FOUR ?= $(if $(filter Linux Darwin FreeBSD,$(shell uname -s)),1,0)
# Optional KR+X vs KR tables use the four-piece image for capture exits.
FIVE ?= 0
NETWORK ?= src/network.inc
# Training checkpoints keep the original evaluator for both search modes.
PLAYNET ?= $(if $(filter 1,$(WIDE)),0,$(if $(filter src/network.inc,$(NETWORK)),1,0))
INTENT ?= src/intent.inc
CPPFLAGS += -Isrc
CXXFLAGS ?= -O3 -DNDEBUG
CXXFLAGS += -std=c++20 -Wall -Wextra -Wpedantic -Wshadow -pthread $(ARCH)
LDLIBS += -pthread
CORE = $(addprefix $(BUILD)/,board.o book.o evaluate.o network.o kpk.o matebase.o pawnmate.o threebase.o pawnbase.o notice.o intent.o perception.o choice.o search.o)

ifeq ($(PLAYNET),1)
CORE += $(BUILD)/playnet.o
else
CPPFLAGS += -DPARALLAX_NO_PLAYNET
endif

ifeq ($(WIDE),1)
CPPFLAGS += -DPARALLAX_WIDE
endif

ifeq ($(FOUR),1)
CPPFLAGS += -DPARALLAX_FOUR
CORE += $(BUILD)/fourbase.o $(BUILD)/fourdata.o
endif

ifeq ($(FIVE),1)
ifneq ($(FOUR),1)
$(error FIVE=1 requires FOUR=1)
endif
CPPFLAGS += -DPARALLAX_FIVE
CORE += $(BUILD)/fivebase.o $(BUILD)/fivedata.o
endif

ifeq ($(SYZYGY),1)
CPPFLAGS += -DPARALLAX_SYZYGY $(FATHOM_CPPFLAGS)
CORE += $(BUILD)/syzygy.o
LDLIBS += -lfathom
endif

.PHONY: all native test network-test network-wide-test long-test training-test selfplay-test clean sanitize play tools FORCE
all: $(EXE)

native:
	$(MAKE) all ARCH=-march=native

# Changing options in-place (including FIVE, SYZYGY or ARCH) must never leave a
# mix of incompatible objects behind. Keep the weight choice separate, so
# comparing checkpoints needs only one new object and a relink.
FORCE:

$(BUILD)/.flags: FORCE
	@mkdir -p $(BUILD)
	@echo '$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)' > $@.tmp
	@$(CXX) -dumpmachine >> $@.tmp
	@$(CXX) -dumpfullversion -dumpversion >> $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp

$(BUILD)/.network: FORCE
	@mkdir -p $(BUILD)
	@echo '$(abspath $(NETWORK))' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp

$(BUILD)/.intent: FORCE
	@mkdir -p $(BUILD)
	@echo '$(abspath $(INTENT))' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp

$(EXE): $(CORE) $(BUILD)/main.o
	@mkdir -p $(@D)
	$(CXX) $^ $(LDFLAGS) $(LDLIBS) -o $@.tmp
	@mv -f $@.tmp $@

play: $(EXE)
	$(PYTHON) web/server.py --engine $(EXE)

$(BUILD)/network.o: src/network.cpp $(NETWORK) $(BUILD)/.network $(BUILD)/.flags
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DPARALLAX_NETWORK='"$(abspath $(NETWORK))"' -MMD -MP -c $< -o $@

$(BUILD)/intent.o: src/intent.cpp $(INTENT) $(BUILD)/.intent $(BUILD)/.flags
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DPARALLAX_INTENT='"$(abspath $(INTENT))"' -MMD -MP -c $< -o $@

$(BUILD)/%.o: src/%.cpp $(BUILD)/.flags
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/endgames-%.o: tools/endgames/%.cpp $(BUILD)/.flags
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UNDEBUG -MMD -MP -c $< -o $@

# Bootstrap the three-piece solvers without their generated data. The
# reference validators can also run them without building the larger tables.
$(BUILD)/retro-%.o: src/%.cpp $(BUILD)/.flags
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -UPARALLAX_FOUR -UPARALLAX_FIVE -UNDEBUG -MMD -MP -c $< -o $@

$(BUILD)/generate-endgames: $(addprefix $(BUILD)/,endgames-solve.o endgames-generate.o board.o retro-kpk.o retro-matebase.o retro-pawnmate.o)
	$(CXX) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/generate-three: $(addprefix $(BUILD)/,endgames-three.o board.o retro-kpk.o retro-matebase.o retro-pawnmate.o)
	$(CXX) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/four.bin: $(BUILD)/generate-endgames
	$< $@.tmp
	@mv -f $@.tmp $@

$(BUILD)/three.bin: $(BUILD)/generate-three
	$< $@.tmp
	@mv -f $@.tmp $@

$(BUILD)/fourdata.o: src/fourdata.S $(BUILD)/four.bin $(BUILD)/three.bin $(BUILD)/.flags
	$(CXX) $(ARCH) -DFOUR_DATA='"$(abspath $(BUILD)/four.bin)"' -DTHREE_DATA='"$(abspath $(BUILD)/three.bin)"' -c $< -o $@

ifeq ($(FIVE),1)
$(BUILD)/generate-five: $(addprefix $(BUILD)/,endgames-five.o board.o fourdata.o)
	$(CXX) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/five.bin: $(BUILD)/generate-five
	$< $@.tmp
	@mv -f $@.tmp $@

$(BUILD)/fivedata.o: src/fivedata.S $(BUILD)/five.bin $(BUILD)/.flags
	$(CXX) $(ARCH) -DFIVE_DATA='"$(abspath $(BUILD)/five.bin)"' -c $< -o $@

$(BUILD)/five_test: tests/five_test.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@
endif

$(BUILD)/board_test: tests/board_test.cpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/engine_test: tests/engine_test.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/network_test: tests/network_test.cpp $(BUILD)/network.o $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DPARALLAX_NETWORK='"$(abspath $(NETWORK))"' $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/playnet_test: tests/playnet_test.cpp $(BUILD)/playnet.o $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/minors: tests/minors.cpp $(BUILD)/board.o $(BUILD)/retro-matebase.o
	$(CXX) $(CPPFLAGS) $(FATHOM_CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) -lfathom $(LDLIBS) -o $@

$(BUILD)/pawnbase: tests/pawnbase.cpp $(BUILD)/board.o $(BUILD)/retro-kpk.o $(BUILD)/retro-matebase.o $(BUILD)/pawnbase.o
	$(CXX) $(CPPFLAGS) $(FATHOM_CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) -lfathom $(LDLIBS) -o $@

FOUR_TEST = $(addprefix $(BUILD)/,board.o kpk.o matebase.o pawnmate.o threebase.o fourbase.o fourdata.o)

ifeq ($(FOUR),1)
$(BUILD)/proof-bench: tests/proof_bench.cpp $(FOUR_TEST)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -o $@
endif

$(BUILD)/fourbase: tests/fourbase.cpp $(FOUR_TEST)
	$(CXX) $(CPPFLAGS) $(FATHOM_CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) -lfathom $(LDLIBS) -o $@

$(BUILD)/enpassant: tests/enpassant.cpp $(FOUR_TEST)
	$(CXX) $(CPPFLAGS) $(GAVIOTA_CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(GAVIOTA_LDFLAGS) -lgaviotatb $(LDLIBS) -o $@

$(BUILD)/endgame-frequency: tools/endgames/frequency.cpp training/corpus.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/pack: training/pack.cpp training/corpus.hpp training/checkpoint.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/analysis: training/analysis.cpp training/sample.hpp training/corpus.hpp training/checkpoint.hpp src/network.hpp src/features.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/order: training/order.cpp training/checkpoint.hpp src/ordering.hpp src/notice.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -ffast-math $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/positions: training/positions.cpp training/corpus.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/starts: training/starts.cpp training/corpus.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/book: training/book.cpp training/corpus.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/linear: training/linear.cpp training/sample.hpp training/corpus.hpp src/features.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/network: training/network.cpp training/sample.hpp training/corpus.hpp training/checkpoint.hpp training/chunks.hpp src/network.hpp src/features.hpp $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -ffast-math $< $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/notice: training/notice.cpp training/corpus.hpp $(BUILD)/notice.o $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -ffast-math $< $(BUILD)/notice.o $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/intent: training/intent.cpp training/corpus.hpp training/checkpoint.hpp src/intent.cpp src/intent.hpp $(BUILD)/notice.o $(BUILD)/board.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -ffast-math -DPARALLAX_TRAIN_INTENT $< src/intent.cpp $(BUILD)/notice.o $(BUILD)/board.o $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/choice: training/choice.cpp training/corpus.hpp training/checkpoint.hpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(CORE) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/predict: training/predict.cpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(CORE) $(LDFLAGS) $(LDLIBS) -o $@

$(BUILD)/selfplay: training/selfplay.cpp training/corpus.hpp $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(CORE) $(LDFLAGS) $(LDLIBS) -o $@

tools: $(addprefix $(BUILD)/,pack analysis order positions starts book linear network notice intent choice predict selfplay)

network-test: $(BUILD)/network_test $(if $(filter 1,$(PLAYNET)),$(BUILD)/playnet_test)
	$(BUILD)/network_test
ifeq ($(PLAYNET),1)
	$(BUILD)/playnet_test
endif

# The 256-channel arithmetic fixture is deliberately isolated from the
# production checkpoint. Never link these synthetic weights into the engine.
%/wide-test/fixture.inc: tests/wide_fixture.py
	@mkdir -p $(@D)
	$(PYTHON) $< > $@.tmp
	@mv -f $@.tmp $@

network-wide-test:
	$(MAKE) network-test BUILD=$(BUILD)/wide-test NETWORK=$(BUILD)/wide-test/fixture.inc WIDE=1 FOUR=0 FIVE=0 SYZYGY=0

test: $(BUILD)/board_test $(BUILD)/engine_test network-test $(if $(filter 1,$(FIVE)),$(BUILD)/five_test)
	$(BUILD)/board_test
	$(BUILD)/engine_test
ifeq ($(FIVE),1)
	$(BUILD)/five_test
endif

long-test: $(BUILD)/board_test
	$(BUILD)/board_test --long

training-test: $(addprefix $(BUILD)/,pack analysis network order)
	$(PYTHON) tests/training_test.py --build $(BUILD)

selfplay-test: $(EXE) $(BUILD)/pack $(BUILD)/selfplay
	$(PYTHON) tests/selfplay_test.py --build $(BUILD) --engine $(EXE)

sanitize:
	$(MAKE) test BUILD=$(BUILD)/sanitize LDFLAGS='$(LDFLAGS) -fsanitize=address,undefined' \
		CXXFLAGS='-std=c++20 -O1 -g -pthread -Wall -Wextra -Wpedantic -Wshadow -fno-omit-frame-pointer -fno-sanitize-recover=all -fsanitize=address,undefined $(ARCH)'

clean:
	rm -rf $(BUILD)
	rm -f $(EXE)

-include $(wildcard $(BUILD)/*.d)
