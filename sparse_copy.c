/* sparse_copy.c - copy a file, skip zero runs to make a sparse file */

/* turn on POSIX functions (ftruncate, fchmod) under -std=c17 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>    /* errno */
#include <fcntl.h>    /* open, O_ flags */
#include <stdlib.h>   /* strtol, malloc, free */
#include <string.h>   /* strlen, strerror */
#include <sys/stat.h> /* fstat, struct stat, S_ISREG */
#include <unistd.h>   /* read, write, close, STDERR_FILENO */

#define DEFAULT_BUFFER_SIZE 4096
#define MIN_BUFFER_SIZE     64
#define MAX_BUFFER_SIZE     1048576   /* 1 MiB */

/*
 * write_str - write a string to a file descriptor
 * fd:   where to write (1 = stdout, 2 = stderr)
 * text: string to write, ends with '\0'
 */
static void write_str(int fd, const char *text)
{
    ssize_t result = write(fd, text, strlen(text));
    (void)result;   /* nothing to do if printing fails */
}

/*
 * print_error - print "Error: <action> '<name>': <reason>" to stderr
 * action: what failed, e.g. "cannot open"
 * name:   file name
 * reason taken from errno with strerror
 */
static void print_error(const char *action, const char *name)
{
    write_str(STDERR_FILENO, "Error: ");
    write_str(STDERR_FILENO, action);
    write_str(STDERR_FILENO, " '");
    write_str(STDERR_FILENO, name);
    write_str(STDERR_FILENO, "': ");
    write_str(STDERR_FILENO, strerror(errno));
    write_str(STDERR_FILENO, "\n");
}

/*
 * ask_overwrite - ask the user whether to overwrite an existing destination
 * dst_name: destination file name, shown in the question
 * asks again until the answer line is exactly y/Y or n/N
 * returns 1 for yes, 0 for no or end of input, -1 on read error
 */
static int ask_overwrite(const char *dst_name)
{
    char c;
    char answer;
    int count;
    ssize_t n;

    while (1) {
        write_str(STDOUT_FILENO, "Destination file '");
        write_str(STDOUT_FILENO, dst_name);
        write_str(STDOUT_FILENO, "' already exists. Copying will overwrite its contents.\n");
        write_str(STDOUT_FILENO, "Do you want to continue? (y/n): ");

        /* read one line, one char at a time */
        count = 0;
        answer = '\0';
        while (1) {
            n = read(STDIN_FILENO, &c, 1);
            if (n == -1) {
                if (errno == EINTR) {
                    continue;   /* interrupted by a signal, read again */
                }
                return -1;
            }
            if (n == 0) {
                return 0;       /* end of input (Ctrl+D), treat as no */
            }
            if (c == '\n') {
                break;          /* end of line */
            }
            if (count == 0) {
                answer = c;     /* keep first char */
            }
            count++;
        }

        /* valid only if the line is one char */
        if (count == 1 && (answer == 'y' || answer == 'Y')) {
            return 1;
        }
        if (count == 1 && (answer == 'n' || answer == 'N')) {
            return 0;
        }
        /* anything else: ask again */
    }
}

/*
 * is_zero_byte - check if a byte can be skipped
 * c: the byte
 * returns 1 if c is the char '0' or the null byte '\0', else 0
 */
static int is_zero_byte(char c)
{
    if (c == '0' || c == '\0') {
        return 1;
    }
    return 0;
}

/*
 * write_all - write len bytes from buf to fd, even if write writes less
 * fd:  where to write
 * buf: the bytes
 * len: how many bytes
 * returns 0 on success, -1 on error (errno is set)
 */
static int write_all(int fd, const char *buf, size_t len)
{
    size_t done = 0;
    ssize_t n;

    while (done < len) {
        n = write(fd, buf + done, len - done);
        if (n == -1) {
            if (errno == EINTR) {
                continue;   /* interrupted by a signal, try again */
            }
            return -1;
        }
        done += (size_t)n;  /* partial write: continue from here */
    }
    return 0;
}

/*
 * copy_sparse - copy src to dst, skip runs of zero bytes with lseek
 * src_fd, dst_fd:     open source and destination
 * buf, buffer_size:   buffer to read into, and its size
 * src_name, dst_name: file names, for error messages
 * total:              out - total bytes read from source
 * returns 0 on success, -1 on error (message already printed)
 */
static int copy_sparse(int src_fd, int dst_fd, char *buf, long buffer_size,
                       const char *src_name, const char *dst_name, off_t *total)
{
    ssize_t n;
    ssize_t i;
    ssize_t start;

    *total = 0;

    while (1) {
        /* read up to buffer_size bytes */
        n = read(src_fd, buf, (size_t)buffer_size);
        if (n == -1) {
            if (errno == EINTR) {
                continue;   /* interrupted, read again */
            }
            print_error("cannot read", src_name);
            return -1;
        }
        if (n == 0) {
            break;          /* end of source file */
        }
        *total += n;

        /* split the buffer into zero runs and data runs */
        i = 0;
        while (i < n) {
            start = i;

            if (is_zero_byte(buf[i])) {
                /* zero run: find its end */
                while (i < n && is_zero_byte(buf[i])) {
                    i++;
                }
                /* SEEK_CUR - move forward from current position, no write = hole */
                if (lseek(dst_fd, (off_t)(i - start), SEEK_CUR) == -1) {
                    print_error("cannot seek in", dst_name);
                    return -1;
                }
            } else {
                /* data run: find its end */
                while (i < n && !is_zero_byte(buf[i])) {
                    i++;
                }
                /* one write call per data run */
                if (write_all(dst_fd, buf + start, (size_t)(i - start)) == -1) {
                    print_error("cannot write to", dst_name);
                    return -1;
                }
            }
        }
    }
    return 0;
}

/*
 * parse_buffer_size - convert text to a buffer size
 * text: the number as text, e.g. "512"
 * returns the size, or -1 if not a whole number in 64..1048576
 */
static long parse_buffer_size(const char *text)
{
    char *end;
    long value;

    errno = 0;
    value = strtol(text, &end, 10);

    if (errno != 0) {
        return -1;   /* number too big for long */
    }
    if (end == text || *end != '\0') {
        return -1;   /* empty or not only digits */
    }
    if (value < MIN_BUFFER_SIZE || value > MAX_BUFFER_SIZE) {
        return -1;   /* out of range */
    }
    return value;
}

/*
 * main - check arguments, open files, copy with holes, finish destination
 * usage: ./sparse_copy <source_file> <destination_file> [buffer_size]
 * returns 0 on success or user abort, 1 on any error
 */
int main(int argc, char *argv[])
{
    long buffer_size = DEFAULT_BUFFER_SIZE;
    int src_fd;
    int dst_fd;
    int answer;
    struct stat src_st;
    struct stat dst_st;
    char *buf;
    off_t total;

    /* need 2 or 3 arguments */
    if (argc != 3 && argc != 4) {
        write_str(STDERR_FILENO,
                  "Usage: ./sparse_copy <source_file> <destination_file> [buffer_size]\n");
        return 1;
    }

    /* optional buffer size */
    if (argc == 4) {
        buffer_size = parse_buffer_size(argv[3]);
        if (buffer_size == -1) {
            write_str(STDERR_FILENO,
                      "Error: buffer_size must be a whole number between 64 and 1048576\n");
            return 1;
        }
    }

    /* open source, read only */
    src_fd = open(argv[1], O_RDONLY);
    if (src_fd == -1) {
        print_error("cannot open source", argv[1]);
        return 1;
    }

    /* get source info */
    if (fstat(src_fd, &src_st) == -1) {
        print_error("cannot read info of", argv[1]);
        close(src_fd);
        return 1;
    }

    /* source must be a regular file */
    if (!S_ISREG(src_st.st_mode)) {
        write_str(STDERR_FILENO, "Error: '");
        write_str(STDERR_FILENO, argv[1]);
        write_str(STDERR_FILENO, "' is not a regular file\n");
        close(src_fd);
        return 1;
    }

    /* does destination already exist? stat returns 0 if yes */
    if (stat(argv[2], &dst_st) == 0) {
        /* same device and same inode = same file */
        if (dst_st.st_dev == src_st.st_dev && dst_st.st_ino == src_st.st_ino) {
            write_str(STDERR_FILENO, "Error: source and destination are the same file\n");
            close(src_fd);
            return 1;
        }

        answer = ask_overwrite(argv[2]);
        if (answer == -1) {
            print_error("cannot read answer from", "stdin");
            close(src_fd);
            return 1;
        }
        if (answer == 0) {
            write_str(STDOUT_FILENO, "Copy operation aborted by user.\n");
            close(src_fd);
            return 0;
        }
    } else if (errno != ENOENT) {
        /* stat failed for a reason other than "no such file" */
        print_error("cannot check destination", argv[2]);
        close(src_fd);
        return 1;
    }

    /*
     * open destination:
     * O_WRONLY - write only
     * O_CREAT  - create if missing, with mode 0644 (fixed later by fchmod)
     * O_TRUNC  - if it exists, cut it to size 0
     */
    dst_fd = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (dst_fd == -1) {
        print_error("cannot open destination", argv[2]);
        close(src_fd);
        return 1;
    }

    /* buffer on the heap, size chosen at run time */
    buf = malloc((size_t)buffer_size);
    if (buf == NULL) {
        write_str(STDERR_FILENO, "Error: not enough memory for buffer\n");
        close(dst_fd);
        close(src_fd);
        return 1;
    }

    /* copy, making holes for zero runs */
    if (copy_sparse(src_fd, dst_fd, buf, buffer_size, argv[1], argv[2], &total) == -1) {
        free(buf);
        close(dst_fd);
        close(src_fd);
        return 1;
    }
    free(buf);

    /* set exact size, needed when the file ends with a hole */
    if (ftruncate(dst_fd, total) == -1) {
        print_error("cannot set size of", argv[2]);
        close(dst_fd);
        close(src_fd);
        return 1;
    }

    /* same permissions as source, & 0777 keeps only rwx bits */
    if (fchmod(dst_fd, src_st.st_mode & 0777) == -1) {
        print_error("cannot set permissions of", argv[2]);
        close(dst_fd);
        close(src_fd);
        return 1;
    }

    /* close both files, close can fail too */
    if (close(dst_fd) == -1) {
        print_error("cannot close", argv[2]);
        close(src_fd);
        return 1;
    }
    if (close(src_fd) == -1) {
        print_error("cannot close", argv[1]);
        return 1;
    }

    return 0;
}
