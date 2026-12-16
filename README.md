# sparse-copy

Sparse file copy in C (System Programming, ex1).

The program copies a file. Runs of '0' or '\0' bytes are skipped with lseek instead of written, so the destination becomes a sparse file that uses fewer disk blocks.

## Build

    make

## Run

    ./sparse_copy SOURCE DESTINATION [BUFFER_SIZE]

BUFFER_SIZE is optional: 64 to 1048576 bytes, default 4096.

## Files

- sparse_copy.c - the program
- Makefile - build with the course flags

The sparse_copy executable was built and tested on the college Linux VM (Ubuntu 24.04).
