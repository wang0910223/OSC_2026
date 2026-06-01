#include "../include/utils.h"

void memset(char *s, int ch, int size) {
    if (!size) return;
    
    ch &= 0xFF;
    while (size--) *s++ = ch;
    
    return;
}

int strcmp(const char *s1, const char *s2) {
    unsigned char c1, c2;

    while (1) {
        c1 = *s1++;
        c2 = *s2++;
        if (c1 != c2)
            return c1 - c2;
        
        if (!c1) break;
    }
    
    return 0;
}
int strncmp(const char *s1, const char *s2, int n) {
    unsigned char c1, c2;

    while (n > 0) {
        c1 = *s1++;
        c2 = *s2++;
        if (c1 != c2)
            return c1 - c2;
        
        if (!c1) break;
        n--;
    }
    
    return 0;
}

void *memcpy(void *dest, const void *src, int n) {
    char *d = dest;
    const char *s = src;
    while (n--)
        *d++ = *s++;
    return dest;
}

int strlen(const char *s) {
    int len = 0;
    while (*s++) len++;
    return len;
}

char *strncpy(char *dest, const char *src, int n) {
    char *d = dest;
    while (n > 0 && *src) {
        *d++ = *src++;
        n--;
    }
    while (n > 0) {
        *d++ = '\0';
        n--;
    }
    return dest;
}

char *strcpy(char *dest, const char *src) {
    char *d = dest;
    while ((*d++ = *src++));
    return dest;
}

char *strncat(char *dest, const char *src, int n) {
    char *d = dest;
    while (*d) d++;
    while (n > 0 && *src) {
        *d++ = *src++;
        n--;
    }
    *d = '\0';
    return dest;
}
