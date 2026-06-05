#ifndef __VFS_H__
#define __VFS_H__

#include "types.h"

#define O_CREAT 00000100

// A file instance
struct vnode {
    struct mount* mount;
    struct vnode_operations* v_ops;
    struct file_operations* f_ops;
    // point to the FS specific vnode structure (e.g., tmpfs_node)
    void* internal;
};

// An `opened` file instance
struct file {
    struct vnode* vnode;
    // Current r/w offset in the file
    size_t f_pos;
    struct file_operations* f_ops;
    int flags;
    int ref_count;
};


// A mounted filesystem instance 
// record the root node of the FS and the fs type
struct mount {
    struct vnode* root;
    struct filesystem* fs;
};

struct filesystem {
    const char* name;
    int (*setup_mount)(struct filesystem* fs, struct mount* mount);
};

struct file_operations {
    int (*open)(struct vnode* file_node, struct file** target);
    int (*close)(struct file* file);
    int (*read)(struct file* file, void* buf, size_t len);
    int (*write)(struct file* file, const void* buf, size_t len);
    long (*lseek64)(struct file* file, long offset, int whence);
    int (*ioctl)(struct file* file, unsigned long request, void* arg);
};

struct vnode_operations {
    int (*lookup)(struct vnode* dir_node,
                  struct vnode** target,
                  const char* component_name);
    int (*create)(struct vnode* dir_node,
                  struct vnode** target,
                  const char* component_name);
    int (*mkdir)(struct vnode* dir_node,
                 struct vnode** target,
                 const char* component_name);
};

/* VFS 全域變數與 API */
extern struct mount* rootfs;

void rootfs_init();
void normalize_path(const char* cwd, const char* path, char* out);

int register_filesystem(struct filesystem* fs);
int vfs_open(const char* pathname, int flags, struct file** target);
int vfs_close(struct file* file);
int vfs_read(struct file* file, void* buf, size_t len);
int vfs_write(struct file* file, const void* buf, size_t len);
long vfs_lseek64(struct file* file, long offset, int whence);
int vfs_ioctl(struct file* file, unsigned long request, void* arg);
int vfs_lookup(const char* pathname, struct vnode** target);
int vfs_mkdir(const char* pathname);
int vfs_mount(const char* target, const char* filesystem);

/* Tmpfs 接口宣告 */
int tmpfs_setup_mount(struct filesystem* fs, struct mount* mnt);
int devfs_setup_mount(struct filesystem* fs, struct mount* mnt);

#endif /* __VFS_H__ */
