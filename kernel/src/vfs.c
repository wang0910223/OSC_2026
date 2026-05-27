#include "vfs.h"
#include "kmalloc.h"
#include "utils.h"

#define MAX_FS   16
#define PATH_MAX 255

struct mount* rootfs = NULL;

// An array that record all filesystems types that have been registered to VFS
static struct filesystem fs_list[MAX_FS] = {0};

void rootfs_init() {
    rootfs = kmalloc(sizeof(struct mount));
    struct filesystem tmpfs = {
        .name = "tmpfs",
        .setup_mount = tmpfs_setup_mount
    };
    
    register_filesystem(&tmpfs);
    tmpfs_setup_mount(&tmpfs, rootfs);
    uart_puts("[VFS] Root filesystem (tmpfs) mounted successfully.\n");
}


/* Register the fs type to the VFS list.
 * Then we can use the fs type name to mount the filesystem.
 */
int register_filesystem(struct filesystem* fs) {
    for (int i = 0; i < MAX_FS; i++) {
        if (fs_list[i].name == NULL) {
            fs_list[i].name = fs->name;
            fs_list[i].setup_mount = fs->setup_mount;
            return i;
        }
    }
    return -1;
}

int vfs_open(const char* pathname, int flags, struct file** target) {
    struct vnode* vnode = NULL;
    
    // if the pathname does not exist , then we create it if the O_CREAT flag is set
    if (vfs_lookup(pathname, &vnode) != 0) {
        if (flags & O_CREAT) {
            int last_slash = -1;
            int len = strlen(pathname);
            for (int i = 0; i < len; i++) {
                if (pathname[i] == '/') last_slash = i;
            }
            
            // the path of the directory that contains the target file   
            char dirname[PATH_MAX] = {0};
            if (last_slash == -1) {
                // if no slah, it means it's a relative path and the file is in the current directory
                dirname[0] = '\0';
            } else {
                strncpy(dirname, pathname, last_slash);
                
                // hadle the root directory case 
                if (last_slash == 0) {
                    dirname[0] = '/';
                    dirname[1] = '\0';
                }
            }
            
            // the target file name
            const char* filename = pathname + last_slash + 1;
            
            struct vnode* dir_vnode = NULL;
            if (vfs_lookup(dirname, &dir_vnode) != 0) {
                return -1;
            }
            
            if (dir_vnode->v_ops->create(dir_vnode, &vnode, filename) != 0) {
                return -1;
            }
        } else {
            return -1;
        }
    }
    
    struct file* f = kmalloc(sizeof(struct file));
    if (!f) return -1;
    f->flags = flags;
    f->f_pos = 0;
    f->vnode = vnode;
    f->f_ops = vnode->f_ops;
    
    if (vnode->f_ops->open(vnode, &f) != 0) {
        kfree(f);
        return -1;
    }
    
    *target = f;
    return 0;
}

int vfs_close(struct file* file) {
    uart_puts("[vfs_close] entered\n");
    if (!file) return -1;
    uart_puts("[vfs_close] calling f_ops->close\n");
    return file->f_ops->close(file);
}

int vfs_read(struct file* file, void* buf, size_t len) {
    if (!file) return -1;
    return file->f_ops->read(file, buf, len);
}

int vfs_write(struct file* file, const void* buf, size_t len) {
    if (!file) return -1;
    return file->f_ops->write(file, buf, len);
}

int vfs_lookup(const char* pathname, struct vnode** target) {
    if (strlen(pathname) == 0 || strcmp(pathname, "/") == 0) {
        *target = rootfs->root;
        return 0;
    }
    
    struct vnode* curr_node = rootfs->root;
    char component[PATH_MAX] = {0};
    int idx = 0;
    int len = strlen(pathname);
    
    int start = 0;
    if (pathname[0] == '/') start = 1;
    
    for (int i = start; i < len; i++) {
        if (pathname[i] == '/') {
            component[idx] = '\0';
            if (idx > 0) {
                if (curr_node->v_ops->lookup(curr_node, &curr_node, component) != 0) {
                    return -1;
                }
                while (curr_node->mount) {
                    curr_node = curr_node->mount->root;
                }
                idx = 0;
            }
        } else {
            component[idx++] = pathname[i];
        }
    }
    
    if (idx > 0) {
        component[idx] = '\0';
        if (curr_node->v_ops->lookup(curr_node, &curr_node, component) != 0) {
            return -1;
        }
        while (curr_node->mount) {
            curr_node = curr_node->mount->root;
        }
    }
    
    *target = curr_node;
    return 0;
}

int vfs_mkdir(const char* pathname) {
    int last_slash = -1;
    int len = strlen(pathname);
    for (int i = 0; i < len; i++) {
        if (pathname[i] == '/') last_slash = i;
    }
    
    char dirname[PATH_MAX] = {0};
    if (last_slash == -1) {
        dirname[0] = '\0';
    } else {
        strncpy(dirname, pathname, last_slash);
        if (last_slash == 0) {
            dirname[0] = '/';
            dirname[1] = '\0';
        }
    }
    
    const char* filename = pathname + last_slash + 1;
    if (strlen(filename) == 0) return -1;
    
    struct vnode* dir_vnode = NULL;
    if (vfs_lookup(dirname, &dir_vnode) != 0) {
        return -1;
    }
    
    if (!dir_vnode || !dir_vnode->v_ops || !dir_vnode->v_ops->mkdir) {
        return -1;
    }
    
    struct vnode* target = NULL;
    return dir_vnode->v_ops->mkdir(dir_vnode, &target, filename);
}

int vfs_mount(const char* target, const char* filesystem) {
    struct filesystem* fs = NULL;
    for (int i = 0; i < MAX_FS; i++) {
        if (fs_list[i].name && strcmp(fs_list[i].name, filesystem) == 0) {
            fs = &fs_list[i];
            break;
        }
    }
    if (!fs) {
        uart_puts("vfs_mount: Filesystem not found\n");
        return -1;
    }
    
    struct vnode* mount_point_vnode = NULL;
    if (vfs_lookup(target, &mount_point_vnode) != 0) {
        uart_puts("vfs_mount: Mount point not found\n");
        return -1;
    }
    
    if (!mount_point_vnode) {
        uart_puts("vfs_mount: Invalid mount point\n");
        return -1;
    }
    
    if (mount_point_vnode->mount != NULL) {
        uart_puts("vfs_mount: Mount point already mounted\n");
        return -1;
    }
    
    // Basic protection: Ensure operations exist.
    // In our VFS layer we can't directly read FS_DIR, but we can verify it has valid v_ops.
    if (!mount_point_vnode->v_ops) {
        uart_puts("vfs_mount: Target has no v_ops (not a valid directory node)\n");
        return -1;
    }
    
    struct mount* mnt = kmalloc(sizeof(struct mount));
    if (!mnt) return -1;
    
    if (fs->setup_mount(fs, mnt) != 0) {
        kfree(mnt);
        return -1;
    }
    
    mount_point_vnode->mount = mnt;
    return 0;
}

