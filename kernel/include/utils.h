#ifndef UTILS_H
#define UTILS_H

void memset(char *s, int ch, int size);
int strcmp(const char *s1, const char *s2);
int strncmp(const char *s1, const char *s2, int n);
void *memcpy(void *dest, const void *src, int n);
int strlen(const char *s);
char *strncpy(char *dest, const char *src, int n);
char *strcpy(char *dest, const char *src);
char *strncat(char *dest, const char *src, int n);


#endif
