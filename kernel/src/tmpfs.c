#include "vfs.h"
#include "kmalloc.h"
#include "utils.h"

#define TMPFS_MAX_FILE_NAME 15
#define TMPFS_MAX_DIR_ENTRY 16
#define TMPFS_MAX_FILE_SIZE 4096

enum fsnode_type { FS_DIR, FS_FILE };

struct tmpfs_vnode {
    enum fsnode_type type;
    char name[TMPFS_MAX_FILE_NAME];
    struct vnode* entry[TMPFS_MAX_DIR_ENTRY];
    char* data;
    size_t size;
};

static int tmpfs_open(struct vnode* file_node, struct file** target);
static int tmpfs_close(struct file* file);
static int tmpfs_read(struct file* file, void* buf, size_t len);
static int tmpfs_write(struct file* file, const void* buf, size_t len);
static int tmpfs_lookup(struct vnode* dir_node, struct vnode** target, const char* component_name);
static int tmpfs_create(struct vnode* dir_node, struct vnode** target, const char* component_name);
static int tmpfs_mkdir(struct vnode* dir_node, struct vnode** target, const char* component_name);

static struct file_operations tmpfs_file_ops = {
    .open = tmpfs_open,
    .close = tmpfs_close,
    .read = tmpfs_read,
    .write = tmpfs_write
};

static struct vnode_operations tmpfs_vnode_ops = {
    .lookup = tmpfs_lookup,
    .create = tmpfs_create,
    .mkdir = tmpfs_mkdir
};

static struct vnode* tmpfs_create_vnode(enum fsnode_type type) {
    struct vnode* vn = kmalloc(sizeof(struct vnode));
    if (!vn) return NULL;
    
    vn->mount = NULL;
    vn->v_ops = &tmpfs_vnode_ops;
    vn->f_ops = &tmpfs_file_ops;
    
    struct tmpfs_vnode* tvn = kmalloc(sizeof(struct tmpfs_vnode));
    if (!tvn) {
        kfree(vn);
        return NULL;
    }
    
    tvn->type = type;
    memset(tvn->name, 0, sizeof(tvn->name));
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        tvn->entry[i] = NULL;
    }
    
    if (type == FS_FILE) {
        tvn->data = kmalloc(TMPFS_MAX_FILE_SIZE);
        if (tvn->data) {
            memset(tvn->data, 0, TMPFS_MAX_FILE_SIZE);
        }
    } else {
        tvn->data = NULL;
    }
    tvn->size = 0;
    
    vn->internal = tvn;
    return vn;
}

/* 
 * create a root node  
 * then fill the root node and the infomation about the FS to the rootfs mount structure 
 */
int tmpfs_setup_mount(struct filesystem* fs, struct mount* mnt) {
    struct vnode* root_node = tmpfs_create_vnode(FS_DIR);
    if (!root_node) return -1;
    
    mnt->root = root_node;
    mnt->fs = fs;
    return 0;
}

static int tmpfs_open(struct vnode* file_node, struct file** target) {
    (*target)->vnode = file_node;
    (*target)->f_ops = &tmpfs_file_ops;
    (*target)->f_pos = 0;
    return 0;
}

static int tmpfs_close(struct file* file) {
    // uart_puts("[tmpfs_close] entered, freeing file\n");
    kfree(file);
    // uart_puts("[tmpfs_close] freed file, returning\n");
    return 0;
}

static int tmpfs_read(struct file* file, void* buf, size_t len) {
    struct tmpfs_vnode* tvn = file->vnode->internal;
    if (tvn->type != FS_FILE) return -1;
    if (file->f_pos >= tvn->size) return 0;
    
    size_t avail = tvn->size - file->f_pos;
    size_t to_read = len < avail ? len : avail;
    
    memcpy(buf, tvn->data + file->f_pos, to_read);
    file->f_pos += to_read;
    return to_read;
}

static int tmpfs_write(struct file* file, const void* buf, size_t len) {
    struct tmpfs_vnode* tvn = file->vnode->internal;
    if (tvn->type != FS_FILE) return -1;
    
    if (file->f_pos + len > TMPFS_MAX_FILE_SIZE) {
        len = TMPFS_MAX_FILE_SIZE - file->f_pos;
    }
    
    memcpy(tvn->data + file->f_pos, buf, len);
    file->f_pos += len;
    
    if (file->f_pos > tvn->size) {
        tvn->size = file->f_pos;
    }
    return len;
}

// return the target vnode if the component name is found in the directory
static int tmpfs_lookup(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    struct tmpfs_vnode* dentry = dir_node->internal;
    if (dentry->type != FS_DIR) return -1;
    
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (!dentry->entry[i]) continue;
        
        struct tmpfs_vnode* inode = dentry->entry[i]->internal;
        if (strcmp(inode->name, component_name) == 0) {
            *target = dentry->entry[i];
            return 0;
        }
    }
    return -1;
}

static int tmpfs_create(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    struct tmpfs_vnode* dentry = dir_node->internal;
    if (dentry->type != FS_DIR) return -1;
    
    // check if the file already exists, if it exists, return -1 (error)
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (dentry->entry[i]) {
            struct tmpfs_vnode* inode = dentry->entry[i]->internal;
            if (strcmp(inode->name, component_name) == 0) {
                return -1;
            }
        }
    }
    
    // find a empty slot to create the new file
    int slot = -1;
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (!dentry->entry[i]) {
            slot = i;
            break;
        }
    }
    if (slot == -1) return -1;
    
    // create the new file vnode and fill the information
    struct vnode* new_vn = tmpfs_create_vnode(FS_FILE);
    if (!new_vn) return -1;
    
    struct tmpfs_vnode* new_tvn = new_vn->internal;
    strncpy(new_tvn->name, component_name, TMPFS_MAX_FILE_NAME - 1);
    new_tvn->name[TMPFS_MAX_FILE_NAME - 1] = '\0';
    
    dentry->entry[slot] = new_vn;
    *target = new_vn;
    return 0;
}

static int tmpfs_mkdir(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    struct tmpfs_vnode* dentry = dir_node->internal;
    if (dentry->type != FS_DIR) return -1;
    
    // check if the file already exists, if it exists, return -1 (error)
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (dentry->entry[i]) {
            struct tmpfs_vnode* inode = dentry->entry[i]->internal;
            if (strcmp(inode->name, component_name) == 0) {
                return -1;
            }
        }
    }
    
    // find a empty slot to create the new directory
    int slot = -1;
    for (int i = 0; i < TMPFS_MAX_DIR_ENTRY; i++) {
        if (!dentry->entry[i]) {
            slot = i;
            break;
        }
    }
    if (slot == -1) return -1;
    
    // create the new directory vnode and fill the information
    struct vnode* new_vn = tmpfs_create_vnode(FS_DIR);
    if (!new_vn) return -1;
    
    struct tmpfs_vnode* new_tvn = new_vn->internal;
    strncpy(new_tvn->name, component_name, TMPFS_MAX_FILE_NAME - 1);
    new_tvn->name[TMPFS_MAX_FILE_NAME - 1] = '\0';
    
    dentry->entry[slot] = new_vn;
    *target = new_vn;
    return 0;
}

