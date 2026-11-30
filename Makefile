CC = g++
OPT = -O3
WARN = -Wall

# Directory holding the sources and the header
SRCDIR = src

CFLAGS = $(OPT) $(WARN) -I$(SRCDIR)

# List all your .cc files here (source files, excluding header files)
SIM_SRC = $(SRCDIR)/main.cc $(SRCDIR)/sim.cc

# Corresponding object files, built next to the sources
SIM_OBJ = $(SIM_SRC:.cc=.o)

#################################

# default rule

all: sim
	@echo "my work is done here..."

# rule for making sim (the binary lands at the repo root)

sim: $(SIM_OBJ)
	$(CC) -o sim $(CFLAGS) $(SIM_OBJ) -lm
	@echo "-----------DONE WITH SIM-----------"

# generic rule for converting any src/*.cc file into src/*.o
# $< is the .cc file, $@ is the .o file

$(SRCDIR)/%.o: $(SRCDIR)/%.cc $(SRCDIR)/sim.h
	$(CC) $(CFLAGS) -c $< -o $@

# type "make clean" to remove all .o files plus the sim binary

clean:
	rm -f $(SRCDIR)/*.o sim

# type "make clobber" to remove all .o files (leave sim binary)

clobber:
	rm -f $(SRCDIR)/*.o