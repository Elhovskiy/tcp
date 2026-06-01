CC=g++
CFLAGS=-std=c++17 -Wall -Wextra
LDFLAGS=-lboost_program_options
SOURCES=src/main.cpp src/connection.cpp src/work.cpp src/interface.cpp
OBJECTS=$(SOURCES:.cpp=.o)
EXECUTABLE=server
all: $(SOURCES) $(EXECUTABLE)

$(EXECUTABLE): $(OBJECTS)
	$(CC) $(CFLAGS) $(OBJECTS) -o $@ $(LDFLAGS)

.cpp.o:
	$(CC) $(CFLAGS) -c $< -o $@
clean:
	rm -f $(OBJECTS) $(EXECUTABLE)