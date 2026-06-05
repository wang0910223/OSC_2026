#include "uart.h"
#include "shell.h"
#include "dtb.h"
#include "buddy.h"
#include "types.h"
#include "trap.h"
#include "kmalloc.h"
#include "timer.h"
#include "plic.h"
#include "riscv.h"
#include "thread.h"
#include "video.h"
#include "vm.h"
#include "vfs.h"
#include "utils.h"
#include "../include/ramfs.h"

int boot_hart_id;

void vfs_basic1_test(void) {
    struct file* f;
    char buf[64] = {0};
    int len;

    uart_puts("----- VFS Basic Exercise 1 Test Start -----\n");
    
    if (vfs_open("/file.txt", O_CREAT, &f) == 0) {
        uart_puts("[TEST] Opened /file.txt with O_CREAT\n");
        len = vfs_write(f, "Operating Systems Capstone", 26);
        uart_puts("Write success! Bytes written: ");
        uart_hex(len);
        uart_puts("\n");
        vfs_close(f);
        uart_puts("[TEST] Closed file after writing\n");
    } else {
        uart_puts("Failed to open /file.txt with O_CREAT\n");
    }

    if (vfs_open("/file.txt", 0, &f) == 0) {
        uart_puts("[TEST] Opened /file.txt for reading\n");
        len = vfs_read(f, buf, sizeof(buf) - 1);
        uart_puts("[TEST] Read completed\n");
        buf[len] = '\0';
        uart_puts("Read content: ");
        uart_puts(buf);
        uart_puts("\nBytes read: ");
        uart_hex(len);
        uart_puts("\n");
        uart_puts("[TEST] Closing file...\n");
        vfs_close(f);
        uart_puts("[TEST] File closed\n");
    } else {
        uart_puts("Failed to open /file.txt for reading\n");
    }

    if (strcmp(buf, "Operating Systems Capstone") == 0) {
        uart_puts("VFS Basic Exercise 1 Test PASSED!\n");
    } else {
        uart_puts("VFS Basic Exercise 1 Test FAILED!\n");
    }
    
    uart_puts("----- VFS Basic Exercise 1 Test End -----\n");
}

void vfs_basic2_test(void) {
    struct file* f;
    char buf[64] = {0};
    int len;

    uart_puts("----- VFS Basic Exercise 2 Test Start -----\n");

    // 1. Create mount directory
    if (vfs_mkdir("/mnt") != 0) {
        uart_puts("Failed to mkdir /mnt\n");
        return;
    }
    uart_puts("[TEST] mkdir /mnt success\n");

    // 2. Mount new tmpfs on /mnt
    if (vfs_mount("/mnt", "tmpfs") != 0) {
        uart_puts("Failed to mount tmpfs on /mnt\n");
        return;
    }
    uart_puts("[TEST] mount tmpfs on /mnt success\n");

    // 3. Create a file inside /mnt (cross mount point)
    if (vfs_open("/mnt/file.txt", O_CREAT, &f) == 0) {
        uart_puts("[TEST] Opened /mnt/file.txt with O_CREAT\n");
        len = vfs_write(f, "Multi-level VFS Mount Test", 27);
        uart_puts("Write success! Bytes written: ");
        uart_hex(len);
        uart_puts("\n");
        vfs_close(f);
    } else {
        uart_puts("Failed to open /mnt/file.txt with O_CREAT\n");
        return;
    }

    // 4. Read back the file
    if (vfs_open("/mnt/file.txt", 0, &f) == 0) {
        uart_puts("[TEST] Opened /mnt/file.txt for reading\n");
        len = vfs_read(f, buf, sizeof(buf) - 1);
        buf[len] = '\0';
        uart_puts("Read content: ");
        uart_puts(buf);
        uart_puts("\n");
        vfs_close(f);
    } else {
        uart_puts("Failed to open /mnt/file.txt for reading\n");
        return;
    }

    if (strcmp(buf, "Multi-level VFS Mount Test") == 0) {
        uart_puts("VFS Basic Exercise 2 Test PASSED!\n");
    } else {
        uart_puts("VFS Basic Exercise 2 Test FAILED!\n");
    }
    
    uart_puts("----- VFS Basic Exercise 2 Test End -----\n");
}

void vfs_basic4_test(void) {
    struct file* f;
    char buf[64] = {0};
    int len;

    uart_puts("----- VFS Basic Exercise 4 Test Start -----\n");

    if (vfs_open("/ramfs/vfs.bin", 0, &f) == 0) {
        uart_puts("[TEST] Opened /ramfs/hello.txt\n");
        len = vfs_read(f, buf, sizeof(buf) - 1);
        buf[len] = '\0';
        uart_puts("Read content: ");
        uart_puts(buf);
        uart_puts("\n");
        vfs_close(f);
    } else {
        uart_puts("[TEST] Failed to open /ramfs/hello.txt\n");
    }

    if (vfs_open("/ramfs/test_write.txt", O_CREAT, &f) == 0) {
        uart_puts("[TEST] Error: Managed to create file on read-only ramfs!\n");
        vfs_close(f);
    } else {
        uart_puts("[TEST] Correctly failed to create file on ramfs\n");
    }

    if (vfs_mkdir("/ramfs/test_dir") == 0) {
        uart_puts("[TEST] Error: Managed to mkdir on read-only ramfs!\n");
    } else {
        uart_puts("[TEST] Correctly failed to mkdir on ramfs\n");
    }

    uart_puts("----- VFS Basic Exercise 4 Test End -----\n");
}

void main(int hart_id, void *dtb_ptr)
{
    boot_hart_id = hart_id;

    dtb_ptr = __va(dtb_ptr);

    /* Step 1: Register the DTB address so the parser can use it. */
    dtb_set_addr(dtb_ptr);

    /* Step 2: Resolve UART base address from the devicetree. */
    unsigned long u_base = dtb_get_reg("/soc/serial");
    if (u_base == 0)
        u_base = dtb_get_reg("/soc/uart");

    /* Step 3: Override the UART driver's base address before first use.
     * At this point uart_puts uses synchronous polling (no IRQ yet). */
    uart_set_base((unsigned long)__va(u_base));
    uart_puts("Entered main!\n");
    dtb_load_initrd_addr();
    if (cpio_addr)
        cpio_addr = (char *)__va(cpio_addr);

    drop_identity_map();


#ifdef DEBUG
    uart_puts("\ndtb base=");
    uart_hex((unsigned long)dtb_ptr);
    uart_puts("\nUART base=");
    uart_hex((unsigned long)u_base);
    uart_puts("\n");
    uart_puts("\ninitrd base=");
    uart_hex((unsigned long)cpio_addr);
#endif

    /* Step 3.5: Initialize Video (reserve FB memory if needed) */
    video_init();

    /* Step 4: Initialize the buddy page-frame allocator. */
    buddy_init();
    extern int buddy_is_ready;
    buddy_is_ready = 1;

    /* Step 5: Initialize the dynamic memory allocator (chunk pools). */
    kmalloc_init();

    /* Step 6: Install trap vector BEFORE enabling any interrupts. */
    trap_init();

    /* Step 7: Start core timer. */
    core_timer_enable();

    /* Step 8: Now safe to initialize PLIC and switch UART to async mode.
     * The trap vector is already pointing at our handler,
     * so any UART IRQ that fires will be caught correctly. */
     
    plic_init();
    uart_intr_enable();

    // VFS & rootfs initialization
    rootfs_init();
    
    struct filesystem ramfs = {
        .name = "ramfs",
        .setup_mount = ramfs_setup_mount
    };
    register_filesystem(&ramfs);
    
    // Bootstrap: create idle task for current context (main), set tp
    struct task_struct *idle_thread = thread_create(idle);
    asm volatile("mv tp, %0" : : "r"(idle_thread));

    /* Step 9: Open global S-mode interrupts (timer + external). */
    asm volatile("csrs sie, %0" :: "r"(SIE_SEIE));   //  enable external, 9th bit
    // enable global interrupt and permit S-mode access to user pages (SUM)
    asm volatile("csrs sstatus, %0" :: "r"(SSTATUS_SIE | SSTATUS_SUM));
    
    // lab7 Basic Exercise 1 
    vfs_basic1_test();
    
    // lab7 Basic Exercise 2 
    vfs_basic2_test();

    // Mount ramfs for Basic Exercise 4
    vfs_mkdir("/ramfs");
    vfs_mount("/ramfs", "ramfs");

    // Mount devfs for Advanced Exercise 1
    struct filesystem devfs = {
        .name = "devfs",
        .setup_mount = devfs_setup_mount
    };
    register_filesystem(&devfs);
    vfs_mkdir("/dev");
    vfs_mount("/dev", "devfs");

    // lab7 Basic Exercise 4
    vfs_basic4_test();

    // Create shell as a separate thread
    thread_create(shell);

    // main becomes the idle loop
    idle();

    return;
}