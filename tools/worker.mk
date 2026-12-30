# Additional makefile for both checkouts, including the older control.
# Linux, libstdc++ and a linker supporting --wrap.
WORKER_SRC := $(dir $(lastword $(MAKEFILE_LIST)))match_worker.cpp
.PHONY: match-worker
match-worker: $(BUILD)/match-worker

$(BUILD)/match-worker: $(WORKER_SRC) $(CORE)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $^ $(LDFLAGS) $(LDLIBS) -Wl,--wrap=_ZNSt6chrono3_V212steady_clock3nowEv -o $@
