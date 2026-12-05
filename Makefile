CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
SRC      := $(wildcard src/*.cpp)
OBJ      := $(SRC:src/%.cpp=build/%.o)

papertrail: $(OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ)

build/%.o: src/%.cpp src/*.h | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build:
	mkdir -p build

# Run through sh so it works even if the execute bit was lost (zip, Windows copy).
test: papertrail
	sh ./tests/run_tests.sh

clean:
	rm -rf build papertrail unit_tests fuzz_*.txt

.PHONY: test clean

unit: tests/unit_tests.cpp src/linetree.cpp src/bptree.cpp src/*.h
	$(CXX) $(CXXFLAGS) -o unit_tests tests/unit_tests.cpp src/linetree.cpp src/bptree.cpp
	./unit_tests
