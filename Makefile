CXX = c++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra -Wpedantic -pthread
CPPFLAGS = -I.deps
LDLIBS = -lsqlite3 -pthread

.PHONY: all deps run test clean
all: deps
	@mkdir -p build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) main.cpp -o build/taskflow $(LDLIBS)

deps:
	python3 bootstrap.py

run: all
	./build/taskflow

test: all
	python3 test_api.py ./build/taskflow

clean:
	rm -rf build
