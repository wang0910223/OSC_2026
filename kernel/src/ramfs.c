#include "../include/ramfs.h"
#include "../include/kmalloc.h"
#include "../include/utils.h"
#include "../include/cpio.h"
#include "../include/uart.h"
#include "../include/dtb.h"

static int ramfs_open(struct vnode* file_node, struct file** target);
static int ramfs_close(struct file* file);
static int ramfs_read(struct file* file, void* buf, size_t len);
static int ramfs_write(struct file* file, const void* buf, size_t len);
static int ramfs_lookup(struct vnode* dir_node, struct vnode** target, const char* component_name);
static int ramfs_create(struct vnode* dir_node, struct vnode** target, const char* component_name);
static int ramfs_mkdir(struct vnode* dir_node, struct vnode** target, const char* component_name);

static struct file_operations ramfs_file_ops = {
    .open = ramfs_open,
    .close = ramfs_close,
    .read = ramfs_read,
    .write = ramfs_write
};

static struct vnode_operations ramfs_vnode_ops = {
    .lookup = ramfs_lookup,
    .create = ramfs_create,
    .mkdir = ramfs_mkdir
};

static struct vnode* ramfs_create_vnode(enum ramfs_node_type type, const char* name, const char* data, size_t size) {
    // uart_puts("ramfs_create: ");
    // uart_puts((char *)name);
    // uart_puts(" ,size: ");
    // uart_dec(size);
    // uart_puts("\n");

    struct vnode* vn = kmalloc(sizeof(struct vnode));
    if (!vn) {
        // uart_puts("[ramfs_create_vnode] Error: kmalloc failed for vnode\n");
        return NULL;
    }
    
    vn->mount = NULL;
    vn->v_ops = &ramfs_vnode_ops;
    vn->f_ops = &ramfs_file_ops;
    
    struct ramfs_vnode* rvn = kmalloc(sizeof(struct ramfs_vnode));
    if (!rvn) {
        // uart_puts("[ramfs_create_vnode] Error: kmalloc failed for ramfs_vnode\n");
        kfree(vn);
        return NULL;
    }
    
    rvn->type = type;
    strncpy(rvn->name, name, RAMFS_MAX_FILE_NAME - 1);
    rvn->name[RAMFS_MAX_FILE_NAME - 1] = '\0';
    for (int i = 0; i < RAMFS_MAX_DIR_ENTRY; i++) {
        rvn->entry[i] = NULL;
    }
    rvn->data = data;
    rvn->size = size;
    // uart_puts("     rvn->size: ");
    // uart_dec(rvn->size);
    // uart_puts("\n");

    vn->internal = rvn;
    return vn;
}

static unsigned long hex_to_ul_ramfs(const char *s, int n) {
    unsigned long val = 0;
    for (int i = 0; i < n; i++) {
        char c = s[i];
        unsigned long digit;
        if      (c >= '0' && c <= '9') digit = (unsigned long)(c - '0');
        else if (c >= 'a' && c <= 'f') digit = (unsigned long)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = (unsigned long)(c - 'A' + 10);
        else                           digit = 0;
        val = (val << 4) | digit;
    }
    return val;
}

static unsigned long align4_ramfs(unsigned long x) {
    return (x + 3) & ~3UL;
}

int ramfs_setup_mount(struct filesystem* fs, struct mount* mnt) {

    struct vnode* root_node = ramfs_create_vnode(RAMFS_DIR, "", NULL, 0);
    if (!root_node) {
        // uart_puts("[ramfs_setup_mount] Error: failed to create root node\n");
        return -1;
    }
    
    mnt->root = root_node;
    mnt->fs = fs;
    
    if (!cpio_addr) {
        // uart_puts("[ramfs_setup_mount] Warning: cpio_addr is null, returning empty root\n");
        return 0;
    }
    
    char* ptr = (char*)cpio_addr;
    int index = 0;

    // cpio parsing
    while (1) {
        struct cpio_newc_header* hdr = (struct cpio_newc_header*)ptr;
        
        if (hdr->c_magic[0] != '0' ||
            hdr->c_magic[1] != '7' ||
            hdr->c_magic[2] != '0' ||
            hdr->c_magic[3] != '7') {
            break;
        }
        
        unsigned long namesize = hex_to_ul_ramfs(hdr->c_namesize, 8);
        unsigned long filesize = hex_to_ul_ramfs(hdr->c_filesize, 8);
        unsigned long mode = hex_to_ul_ramfs(hdr->c_mode, 8);
        char* name = ptr + 110;
        
        // uart_puts("[ramfs_setup_mount] [#");
        // uart_dec(index++);
        // uart_puts("] parsed entry at ");
        // uart_hex((unsigned long)ptr);
        // uart_puts(": name=\"");
        // uart_puts(name);
        // uart_puts("\", namesize=");
        // uart_dec(namesize);
        // uart_puts(", filesize=");
        // uart_dec(filesize);
        // uart_puts(", mode=");
        // uart_hex(mode);
        // uart_puts("\n");

        if (strcmp(name, "vfs.bin") == 0) {
            // uart_puts("[ramfs] parsed vfs.bin filesize: ");
            // uart_dec(filesize);
            // uart_puts("\n");
        }
        
        if (strcmp(name, "TRAILER!!!") == 0) {
            // uart_puts("[ramfs_setup_mount] met TRAILER!!!, parsing stops.\n");
            break;
        }
        
        char* clean_name = name;
        if (clean_name[0] == '.' && clean_name[1] == '/') {
            clean_name += 2;
        }
        
        unsigned long header_plus_name = align4_ramfs(110 + namesize);
        const char* file_data = ptr + header_plus_name;
        
        if (clean_name[0] != '\0' && strcmp(clean_name, ".") != 0) {
            struct vnode* curr_node = root_node;
            char segment[RAMFS_MAX_FILE_NAME];
            char* p = clean_name;
            
            // since the file name may be a nested-path name (e.g. "a/b/c"), 
            // we need to parse the path and create the directory structure
            while (*p) {
                // extract the first component name
                int s_idx = 0;
                while (*p && *p != '/') {
                    if (s_idx < RAMFS_MAX_FILE_NAME - 1) {
                        segment[s_idx++] = *p;
                    }
                    p++;
                }
                segment[s_idx] = '\0';
                
                // check if it's the last component name
                int is_last = (*p == '\0' || (*p == '/' && *(p+1) == '\0'));
                if (*p == '/') p++;
                
                struct ramfs_vnode* curr_rvn = curr_node->internal;
                struct vnode* next_node = NULL;

                // look for the next node in the directory
                for (int i = 0; i < RAMFS_MAX_DIR_ENTRY; i++) {
                    if (curr_rvn->entry[i]) {
                        struct ramfs_vnode* entry_rvn = curr_rvn->entry[i]->internal;
                        if (strcmp(entry_rvn->name, segment) == 0) {
                            next_node = curr_rvn->entry[i];
                            break;
                        }
                    }
                }
                
                if (is_last) {
                    // if the next node is not found, create it
                    if (!next_node) {
                        // grep -r "S_IFMT" /usr/include/   (find the file type mask)
                        enum ramfs_node_type ftype = ((mode & 0170000) == 0040000) ? RAMFS_DIR : RAMFS_FILE;
                        const char* dptr = (ftype == RAMFS_FILE) ? file_data : NULL;
                        struct vnode* new_vn = ramfs_create_vnode(ftype, segment, dptr, filesize);
                        
                        int added = 0;
                        for (int i = 0; i < RAMFS_MAX_DIR_ENTRY; i++) {
                            if (!curr_rvn->entry[i]) {
                                curr_rvn->entry[i] = new_vn;
                                added = 1;
                                break;
                            }
                        }
                        if (!added) {
                            // uart_puts("[ramfs_setup_mount] Error: directory entry list full!\n");
                        }
                    }
                } else {
                    // if the next node is not found, create it
                    if (!next_node) {
                        struct vnode* new_vn = ramfs_create_vnode(RAMFS_DIR, segment, NULL, 0);
                        int added = 0;
                        for (int i = 0; i < RAMFS_MAX_DIR_ENTRY; i++) {
                            if (!curr_rvn->entry[i]) {
                                curr_rvn->entry[i] = new_vn;
                                added = 1;
                                break;
                            }
                        }
                        if (!added) {
                            // uart_puts("[ramfs_setup_mount] Error: directory entry list full!\n");
                        }
                        next_node = new_vn;
                    }
                    curr_node = next_node;
                }
            }
        }
        
        ptr += header_plus_name + align4_ramfs(filesize);
    }
    
    return 0;
}
unsigned long long g=0;

static int ramfs_open(struct vnode* file_node, struct file** target) {
    struct ramfs_vnode* rvn = file_node->internal;
    // uart_puts("[ramfs_open] entered for \"");
    // uart_puts(rvn->name);
    // uart_puts("\", flags: ");
    // uart_dec((*target)->flags);
    // uart_puts("\n");

    
    
    int acc_mode = (*target)->flags & 3; // 0=O_RDONLY, 1=O_WRONLY, 2=O_RDWR
    if (acc_mode == 1 || acc_mode == 2) {
        // uart_puts("[ramfs_open] Error: Writable mode not supported.\n");
        return -1; // Read-only filesystem
    }
    (*target)->vnode = file_node;
    (*target)->f_ops = &ramfs_file_ops;
    (*target)->f_pos = 0;
    return 0;
}

static int ramfs_close(struct file* file) {
    struct ramfs_vnode* rvn = file->vnode->internal;
    // uart_puts("[ramfs_close] entered for \"");
    // uart_puts(rvn->name);
    // uart_puts("\"\n");
    kfree(file);
    // uart_puts("test 3\n");
    return 0;
}

static int ramfs_read(struct file* file, void* buf, size_t len) {
    struct ramfs_vnode* rvn = file->vnode->internal;
    // asm volatile("fence" : : : "memory");
    // while(g++ < 2*1024*1024);
    // uart_puts("[ramfs_read] len: ");
    // uart_dec(len);
    // uart_puts(" f_pos: ");
    // uart_dec(file->f_pos);
    // uart_puts(" size: ");
    // uart_dec(rvn->size);
    // uart_puts(", size addr: ");
    // uart_hex((unsigned long)&(rvn->size));
    // uart_puts(" rvn: ");
    // uart_hex((unsigned long)rvn);
    // uart_puts(" rvn->data: ");
    // uart_hex((unsigned long)rvn->data);
    // uart_puts("\n");
    
    if (rvn->type != RAMFS_FILE) {
        uart_puts("[ramfs_read] Error: target node is not a file!\n");
        return -1;
    }
    
    if (file->f_pos >= rvn->size) {
        uart_puts("[ramfs_read] EOF reached\n");
        return 0;
    }
    
    size_t avail = rvn->size - file->f_pos;
    size_t to_read = len < avail ? len : avail;
    
    // uart_puts("[ramfs_read] copying ");
    // uart_dec(to_read);
    // uart_puts(" bytes from source ");
    // uart_hex((unsigned long)(rvn->data + file->f_pos));
    // uart_puts(" to buffer ");
    // uart_hex((unsigned long)buf);
    // uart_puts("\n");

    memcpy(buf, rvn->data + file->f_pos, to_read);
    file->f_pos += to_read;
    return to_read;
}

static int ramfs_write(struct file* file, const void* buf, size_t len) {
    struct ramfs_vnode* rvn = file->vnode->internal;
    // uart_puts("[ramfs_write] Error: attempted to write to read-only ramfs, file: ");
    // uart_puts(rvn->name);
    // uart_puts(", len: ");
    // uart_dec(len);
    // uart_puts("\n");
    return -1;
}

static int ramfs_lookup(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    uart_puts("[ramfs_lookup] looking for: ");
    uart_puts((char *)component_name);
    uart_puts("\n");
    
    struct ramfs_vnode* dentry = dir_node->internal;
    if (dentry->type != RAMFS_DIR) {
        uart_puts("[ramfs_lookup] Error: parent is not a directory!\n");
        return -1;
    }
    
    for (int i = 0; i < RAMFS_MAX_DIR_ENTRY; i++) {
        if (!dentry->entry[i]) continue;
        
        struct ramfs_vnode* inode = dentry->entry[i]->internal;
        // uart_puts("  - checking entry: \"");
        // uart_puts(inode->name);
        // uart_puts("\"\n");
        if (strcmp(inode->name, component_name) == 0) {
            // uart_puts("[ramfs_lookup] found!\n");
            *target = dentry->entry[i];
            return 0;
        }
    }
    // uart_puts("[ramfs_lookup] NOT found\n");
    return -1;
}

static int ramfs_create(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    uart_puts("[ramfs_create] Error: cannot create file \"");
    uart_puts((char *)component_name);
    uart_puts("\" on read-only ramfs\n");
    return -1;
}

static int ramfs_mkdir(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    uart_puts("[ramfs_mkdir] Error: cannot mkdir \"");
    uart_puts((char *)component_name);
    uart_puts("\" on read-only ramfs\n");
    return -1;
}
