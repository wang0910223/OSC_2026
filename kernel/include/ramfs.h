#ifndef __RAMFS_H__
#define __RAMFS_H__

#include "vfs.h"

#define RAMFS_MAX_FILE_NAME 32
#define RAMFS_MAX_DIR_ENTRY 32

enum ramfs_node_type { 
    RAMFS_DIR = 0, 
    RAMFS_FILE = 1 
};

struct ramfs_vnode {
    enum ramfs_node_type type;
    char name[RAMFS_MAX_FILE_NAME];
    struct vnode* entry[RAMFS_MAX_DIR_ENTRY];
    const char* data;
    size_t size;
};

int ramfs_setup_mount(struct filesystem* fs, struct mount* mnt);

#endif /* __RAMFS_H__ */
