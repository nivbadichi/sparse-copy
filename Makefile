# Makefile for sparse_copy

CC = gcc
CFLAGS = -std=c17 -Wall -Wextra -Werror -pedantic

# default target: build the program
sparse_copy: sparse_copy.c
	$(CC) $(CFLAGS) sparse_copy.c -o sparse_copy

# remove the program and test outputs
clean:
	rm -f sparse_copy sparse_output.bin sparse_output_trace.bin

.PHONY: clean
