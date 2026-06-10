#include "vfs.h"
#include "kmalloc.h"
#include "utils.h"
#include "uart.h"
#include "video.h"
#include "vm.h"

enum devnode_type { DEV_DIR, DEV_UART, DEV_FB };

struct devfs_vnode {
    enum devnode_type type;
    char name[16];
    struct vnode* uart_vn;
    struct vnode* fb_vn;
};

static int devfs_open(struct vnode* file_node, struct file** target) {
    (*target)->vnode = file_node;
    (*target)->f_pos = 0;
    return 0;
}

static int devfs_close(struct file* file) {
    kfree(file);
    return 0;
}

static int devfs_uart_read(struct file* file, void* buf, size_t len) {
    char *cbuf = (char *)buf;
    size_t read_bytes = 0;
    unsigned long saved_sstatus;
    asm volatile("csrr %0, sstatus" : "=r"(saved_sstatus));
    asm volatile("csrs sstatus, 2"); // Enable interrupts to prevent deadlock in uart_getc_raw
    for (size_t i = 0; i < len; i++) {
        cbuf[i] = uart_getc();
        read_bytes++;
    }
    asm volatile("csrw sstatus, %0" :: "r"(saved_sstatus));
    return read_bytes;
}

static int devfs_uart_write(struct file* file, const void* buf, size_t len) {
    const char *cbuf = (const char *)buf;
    for (size_t i = 0; i < len; i++) {
        uart_putc(cbuf[i]);
    }
    return len;
}

static int devfs_fb_read(struct file* file, void* buf, size_t len) {
    return -1; // Framebuffer is typically write-only or needs special handling
}

struct framebuffer_info {
    unsigned int width;
    unsigned int height;
    unsigned int bpp; // byte per pixel
};

#define FB_IOCTL_GET_INFO 0

static int devfs_fb_write(struct file* file, const void* buf, size_t len) {
    size_t max_size = FB_WIDTH * FB_HEIGHT * FB_BPP;
    if (file->f_pos >= max_size) return 0;
    if (file->f_pos + len > max_size) {
        len = max_size - file->f_pos;
    }
    
    void* dst = (char*)__va(FB_BASE) + file->f_pos;
    memcpy(dst, buf, len);
    
    video_flush_dcache(dst, len);
    
    file->f_pos += len;
    return len;
}

/*
 * set the file position (file->f_pos)
 */
static long devfs_fb_lseek64(struct file* file, long offset, int whence) {
    if (whence == 0) { // SEEK_SET
        if (offset < 0 || offset > FB_WIDTH * FB_HEIGHT * FB_BPP) return -1;
        file->f_pos = offset;
        return file->f_pos;
    }
    return -1;
}

static int devfs_fb_ioctl(struct file* file, unsigned long request, void* arg) {
    if (request == FB_IOCTL_GET_INFO) {
        struct framebuffer_info* fb_info = (struct framebuffer_info*)arg;
        if (!fb_info) return -1;
        fb_info->width = FB_WIDTH;
        fb_info->height = FB_HEIGHT;
        fb_info->bpp = FB_BPP;
        return 0;
    }
    return -1;
}

static int devfs_lookup(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    struct devfs_vnode* dvn = dir_node->internal;
    if (dvn->type != DEV_DIR) return -1;
    
    if (strcmp(component_name, "uart") == 0) {
        *target = dvn->uart_vn;
        return 0;
    }
    if (strcmp(component_name, "fb") == 0) {
        *target = dvn->fb_vn;
        return 0;
    }
    return -1;
}

static int devfs_create(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    return -1; // Read-only file system
}

static int devfs_mkdir(struct vnode* dir_node, struct vnode** target, const char* component_name) {
    return -1; // Read-only file system
}

static struct file_operations devfs_file_ops = {
    .open = devfs_open,
    .close = devfs_close,
    .read = NULL,
    .write = NULL
};

static struct file_operations devfs_uart_ops = {
    .open = devfs_open,
    .close = devfs_close,
    .read = devfs_uart_read,
    .write = devfs_uart_write
};

static struct file_operations devfs_fb_ops = {
    .open = devfs_open,
    .close = devfs_close,
    .read = devfs_fb_read,
    .write = devfs_fb_write,
    .lseek64 = devfs_fb_lseek64,
    .ioctl = devfs_fb_ioctl
};

static struct vnode_operations devfs_vnode_ops = {
    .lookup = devfs_lookup,
    .create = devfs_create,
    .mkdir = devfs_mkdir
};


/*
 * Build root node, uart node, and fb node
 */
int devfs_setup_mount(struct filesystem* fs, struct mount* mnt) {
    // Create root vnode of devfs
    struct vnode* root_node = kmalloc(sizeof(struct vnode));
    if (!root_node) return -1;
    
    root_node->mount = NULL;
    root_node->v_ops = &devfs_vnode_ops;
    root_node->f_ops = &devfs_file_ops;
    
    struct devfs_vnode* root_internal = kmalloc(sizeof(struct devfs_vnode));
    if (!root_internal) {
        kfree(root_node);
        return -1;
    }
    root_internal->type = DEV_DIR;
    strcpy(root_internal->name, "dev");
    root_node->internal = root_internal;
    
    // Pre-allocate uart vnode
    struct vnode* uart_vn = kmalloc(sizeof(struct vnode));
    if (!uart_vn) {
        kfree(root_internal);
        kfree(root_node);
        return -1;
    }
    uart_vn->mount = NULL;
    uart_vn->v_ops = &devfs_vnode_ops;
    uart_vn->f_ops = &devfs_uart_ops;
    
    struct devfs_vnode* uart_internal = kmalloc(sizeof(struct devfs_vnode));
    if (!uart_internal) {
        kfree(uart_vn);
        kfree(root_internal);
        kfree(root_node);
        return -1;
    }
    uart_internal->type = DEV_UART;
    strcpy(uart_internal->name, "uart");
    uart_vn->internal = uart_internal;
    
    // Pre-allocate fb vnode
    struct vnode* fb_vn = kmalloc(sizeof(struct vnode));
    if (!fb_vn) {
        kfree(uart_internal);
        kfree(uart_vn);
        kfree(root_internal);
        kfree(root_node);
        return -1;
    }
    fb_vn->mount = NULL;
    fb_vn->v_ops = &devfs_vnode_ops;
    fb_vn->f_ops = &devfs_fb_ops;
    
    struct devfs_vnode* fb_internal = kmalloc(sizeof(struct devfs_vnode));
    if (!fb_internal) {
        kfree(fb_vn);
        kfree(uart_internal);
        kfree(uart_vn);
        kfree(root_internal);
        kfree(root_node);
        return -1;
    }
    fb_internal->type = DEV_FB;
    strcpy(fb_internal->name, "fb");
    fb_vn->internal = fb_internal;
    
    root_internal->uart_vn = uart_vn;
    root_internal->fb_vn = fb_vn;
    
    mnt->root = root_node;
    mnt->fs = fs;
    return 0;
}
