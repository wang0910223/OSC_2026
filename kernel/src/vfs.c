#include "vfs.h"
#include "kmalloc.h"
#include "utils.h"
#include "thread.h"

#define MAX_FS   16
#define PATH_MAX 255

struct mount* rootfs = NULL;

// An array that record all filesystems types that have been registered to VFS
static struct filesystem fs_list[MAX_FS] = {0};

void normalize_path(const char* cwd, const char* path, char* out) {
    char temp[512];
    
    // 1. Absolute vs relative
    if (path[0] == '/') {
        strncpy(temp, path, sizeof(temp) - 1);
    } else {
        // if it's a relative path, we need to combine it with the cwd
        int cwd_len = strlen(cwd);
        strncpy(temp, cwd, sizeof(temp) - 1);

        // append a '/' to the cwd
        if (cwd_len > 0 && cwd[cwd_len - 1] != '/') {
            strncat(temp, "/", sizeof(temp) - strlen(temp) - 1);
        }

        // concate the relative path to the cwd
        strncat(temp, path, sizeof(temp) - strlen(temp) - 1);
    }
    temp[sizeof(temp) - 1] = '\0';

    // 2. Parse components
    char* components[64];
    int comp_count = 0;
    
    char* p = temp;
    while (*p) {
        // ignore multiple slashes and separate components
        while (*p == '/') {
            *p = '\0';
            p++;
        }
        if (!*p) break;  // parsing end
        
        char* start = p;
        while (*p && *p != '/') p++;
        
        // find the next slash, replace it with '\0' to separate the component
        if (*p == '/') {
            *p = '\0';
            p++;
        }
        
        if (strcmp(start, ".") == 0) {
            // ignore
        } else if (strcmp(start, "..") == 0) {
            if (comp_count > 0) comp_count--; 
        } else {
            if (comp_count < 64) {
                components[comp_count++] = start;
            }
        }
    }
    
    // 3. Reconstruct
    out[0] = '/';
    out[1] = '\0';
    for (int i = 0; i < comp_count; i++) {
        int out_len = strlen(out);
        if (out_len > 1) {
            strncat(out, "/", PATH_MAX - out_len - 1);
        }
        strncat(out, components[i], PATH_MAX - strlen(out) - 1);
    }
}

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


/* 
 * Copy the information of the parameter 'fs' into the 'fs_list' array.
 * Register the fs type to the VFS list.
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


/*
 * 
 */
int vfs_open(const char* pathname, int flags, struct file** target) {
    char norm_path[PATH_MAX];
    struct task_struct* curr_task = get_current();
    const char* cwd = (curr_task && curr_task->cwd_path[0]) ? curr_task->cwd_path : "/";
    normalize_path(cwd, pathname, norm_path);

    struct vnode* vnode = NULL;
    
    // if the pathname does not exist , then we create it if the O_CREAT flag is set
    if (vfs_lookup(norm_path, &vnode) != 0) {
        if (flags & O_CREAT) {

            // find the last slash to separate the dirname and filename
            int last_slash = -1;
            int len = strlen(norm_path);
            for (int i = 0; i < len; i++) {
                if (norm_path[i] == '/') last_slash = i;
            }
            
            // using `dirname` to save the path of the directory that contains the target file   
            char dirname[PATH_MAX] = {0};
            if (last_slash == -1) {
                // if no slah, it means it's a relative path and the file is in the current directory
                dirname[0] = '\0';
            } else {
                strncpy(dirname, norm_path, last_slash);
                // hadle the root directory case 
                if (last_slash == 0) {
                    dirname[0] = '/';
                    dirname[1] = '\0';
                }
            }
            
            // the target file name
            const char* filename = norm_path + last_slash + 1;
            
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
    
    // create the opened file object
    struct file* f = kmalloc(sizeof(struct file));
    if (!f) return -1;
    f->flags = flags;
    f->f_pos = 0;
    f->vnode = vnode;
    f->f_ops = vnode->f_ops;
    f->ref_count = 1;
    
    if (vnode->f_ops->open(vnode, &f) != 0) {
        kfree(f);
        return -1;
    }
    
    *target = f;
    return 0;
}

int vfs_close(struct file* file) {
    // uart_puts("[vfs_close] entered\n");
    if (!file) return -1;
    file->ref_count--;
    if (file->ref_count > 0) {
        return 0;
    }
    // uart_puts("[vfs_close] calling f_ops->close\n");
    return file->f_ops->close(file);
}

int vfs_read(struct file* file, void* buf, size_t len) {
    // uart_puts("[vfs_read]: len: ");
    // uart_dec(len);
    // uart_puts("\n");
    if (!file) return -1;
    return file->f_ops->read(file, buf, len);
}

int vfs_write(struct file* file, const void* buf, size_t len) {
    if (!file) return -1;
    return file->f_ops->write(file, buf, len);
}

long vfs_lseek64(struct file* file, long offset, int whence) {
    if (!file) return -1;
    if (file->f_ops->lseek64) {
        return file->f_ops->lseek64(file, offset, whence);
    }
    // Default fallback for SEEK_SET
    if (whence == 0) {
        if (offset < 0) return -1;
        file->f_pos = offset;
        return file->f_pos;
    }
    return -1;
}

int vfs_ioctl(struct file* file, unsigned long request, void* arg) {
    if (!file) return -1;
    if (file->f_ops->ioctl) {
        return file->f_ops->ioctl(file, request, arg);
    }
    return -1;
}

int vfs_lookup(const char* pathname, struct vnode** target) {
    char norm_path[PATH_MAX];
    struct task_struct* curr_task = get_current();
    const char* cwd = (curr_task && curr_task->cwd_path[0]) ? curr_task->cwd_path : "/";
    normalize_path(cwd, pathname, norm_path);

    struct vnode* root_node = (curr_task && curr_task->root) ? curr_task->root : rootfs->root;

    if (strcmp(norm_path, "/") == 0) {
        *target = root_node;
        return 0;
    }
    
    struct vnode* curr_node = root_node;
    char component[PATH_MAX] = {0};
    int idx = 0;
    int len = strlen(norm_path);
    
    int start = 0;
    if (norm_path[0] == '/') start = 1;
    
    for (int i = start; i < len; i++) {

        // parsing and find each directory vnode
        if (norm_path[i] == '/') {
            component[idx] = '\0';
            if (idx > 0) {

                // the lookup function will return the vnode in curr_node
                if (curr_node->v_ops->lookup(curr_node, &curr_node, component) != 0) {
                    return -1;
                }

                // if the curr_node is a mount point, then move to the root of the mount point
                while (curr_node->mount) {
                    curr_node = curr_node->mount->root;
                }
                idx = 0;
            }
        } else {
            component[idx++] = norm_path[i];
        }
    }
    
    // handle the last directory vnode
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
    char norm_path[PATH_MAX];
    struct task_struct* curr_task = get_current();
    const char* cwd = (curr_task && curr_task->cwd_path[0]) ? curr_task->cwd_path : "/";
    normalize_path(cwd, pathname, norm_path);

    int last_slash = -1;
    int len = strlen(norm_path);
    for (int i = 0; i < len; i++) {
        if (norm_path[i] == '/') last_slash = i;
    }
    
    // using the last slash to find the parent directory path
    char dirname[PATH_MAX] = {0};
    if (last_slash == -1) {
        dirname[0] = '\0';
    } else {
        strncpy(dirname, norm_path, last_slash);
        if (last_slash == 0) {
            dirname[0] = '/';
            dirname[1] = '\0';
        }
    }
    
    const char* filename = norm_path + last_slash + 1;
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

/*
 * Before mounting a FS, the FS should be registered in `fs_list[]`
 * In this function, we find the filesystem object in the `fs_list[]` and then mount it
 */
int vfs_mount(const char* target, const char* filesystem) {
    char norm_target[PATH_MAX];
    struct task_struct* curr_task = get_current();
    const char* cwd = (curr_task && curr_task->cwd_path[0]) ? curr_task->cwd_path : "/";
    normalize_path(cwd, target, norm_target);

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
    if (vfs_lookup(norm_target, &mount_point_vnode) != 0) {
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

