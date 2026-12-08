CXX      ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -pthread
SRC      := src/main.cpp src/generator.cpp src/validator.cpp src/hasher.cpp src/improver.cpp
HDR      := $(wildcard src/*.hpp)

passlab: $(SRC) $(HDR)
	$(CXX) $(CXXFLAGS) $(SRC) -o $@ -lcrypto -lcrypt -largon2

run: passlab
	./passlab

clean:
	rm -f passlab

.PHONY: run clean
