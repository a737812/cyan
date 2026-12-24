/* Minimal freestanding type + libc declarations for the Cyan runtime.
 * cyanrt.c must compile with ONLY a bare C compiler (TinyCC -> gcc),
 * without any system headers. All symbols resolve against the system libc
 * at link/runtime (x86_64 / aarch64 LP64). */
#ifndef CYAN_LIBC_H
#define CYAN_LIBC_H

typedef unsigned long rt_size_t;
typedef long rt_ssize_t;
typedef long intptr_t;
typedef unsigned long uintptr_t;
typedef unsigned int uint32_t;
typedef int int32_t;
typedef unsigned short uint16_t;
typedef long int64_t;
typedef unsigned long uint64_t;

struct rt_timespec { long tv_sec; long tv_nsec; };
typedef struct _IO_FILE FILE;
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

extern void *malloc(rt_size_t);
extern void free(void *);
extern void *realloc(void *, rt_size_t);
extern void exit(int);
extern void _exit(int);
extern int printf(const char *, ...);
extern int fprintf(FILE *, const char *, ...);
extern int snprintf(char *, rt_size_t, const char *, ...);
extern int fflush(FILE *);
extern FILE *fopen(const char *, const char *);
extern int fclose(FILE *);
extern rt_size_t fread(void *, rt_size_t, rt_size_t, FILE *);
extern rt_size_t fwrite(const void *, rt_size_t, rt_size_t, FILE *);
extern int fseek(FILE *, long, int);
extern long ftell(FILE *);
extern char *fgets(char *, int, FILE *);
extern rt_size_t strlen(const char *);
extern int strcmp(const char *, const char *);
extern int strncmp(const char *, const char *, rt_size_t);
extern char *strstr(const char *, const char *);
extern void *memcpy(void *, const void *, rt_size_t);
extern void *memmove(void *, const void *, rt_size_t);
extern void *memset(void *, int, rt_size_t);
extern long long strtoll(const char *, char **, int);
extern int usleep(unsigned int);
extern int clock_gettime(int, struct rt_timespec *);
extern int system(const char *);
struct rt_dirent { unsigned long d_ino; long d_off; unsigned short d_reclen; unsigned char d_type; char d_name[256]; };
extern void *opendir(const char *);
extern struct rt_dirent *readdir(void *);
extern int closedir(void *);
extern int mkdir(const char *, unsigned int);
extern int unlink(const char *);
extern int rmdir(const char *);
extern char *getcwd(char *, rt_size_t);
extern char *getenv(const char *);
extern int rand(void);
extern void *dlopen(const char *, int);
extern void *dlsym(void *, const char *);
extern char *dlerror(void);
extern void srand(unsigned int);

#define RT_SEEK_END 2
#define RT_SEEK_SET 0
#define RT_CLOCK_REALTIME 0
#define RT_CLOCK_MONOTONIC 1

#endif
