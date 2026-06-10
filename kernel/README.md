# Lab7

## Basic 1
## Basic 2
### vfs.h
#### `struct vnode`
``` c
struct vnode {
    struct mount* mount;
    struct vnode_operations* v_ops;
    struct file_operations* f_ops;
    void* internal;
};
```
每一個 file 都會有一個 `vnode` object，可以理解為一種抽象的 file 結構，不管來自什麼樣的 fs 都會用這個通用的結構來紀錄，方便抽象化實做
- `mount`: 如果這個 file 是一個 mount point，則這個欄位會指向一個 `mount object`
- `v_ops`: 指向不同 fs 的 `vnode_operations`
- `f_ops`: 指向不同 fs 的 `file_operations`
- `internal`: 指向 file 在該 fs 的 actual structure (e.g., `struct tmpfs_node`)

#### `struct file`
``` c
struct file {
    struct vnode* vnode;
    // Current r/w offset in the file
    size_t f_pos;
    struct file_operations* f_ops;
    int flags;
    int ref_count;
};
```
opened file 會使用這個 open file object 來紀錄，會被紀錄在打開這個 file 的 thread 的 `fd_table` 中
- `vnode`: 指向 file 的 `vnode`
- `f_pos`: 紀錄目前的讀寫位置
- `f_ops`: 
- `flags`: 開啟檔案時使用的 flag
- `ref_count`: 紀錄這個 file 被幾個 thread 打開了。fork() 時，child 跟 parent 會共用 opened file objects，這時候就會增加這個 counter。

#### `struct mount`
``` c
struct mount {
    struct vnode* root;
    struct filesystem* fs;
};
```
- `root`: 指向該 filesystem 的 root vnode
- `fs`: 指向該 filesystem 的 `filesystem` object

#### `struct filesystem`
``` c
struct filesystem {
    const char* name;
    int (*setup_mount)(struct filesystem* fs, struct mount* mount);
};
```








## Basic 3
### Multitask 環境下，每個 thread 都需要有自己的 VFS 狀態
-  擴充 `struct task_struct` (於 kernel/include/thread.h)
    ``` c
    struct task_struct {
        // ... 現有的欄位 ...

        // 新增：VFS 相關狀態
        struct vnode* cwd;             // 當前工作目錄之 vnode
        struct vnode* root;            // 根目錄之 vnode (一般為 rootfs->root)
        char cwd_path[256];            // 當前工作目錄的絕對路徑字串
        struct file* fd_table[16];     // File Descriptor Table (限制最大 16 個)
    };
    ```
    - 在 thread 建立時，預設繼承 rootfs->root 作為工作目錄與根目錄。
-  擴充 `struct file` (於 kernel/include/vfs.h)
    ``` c
    struct file {
        struct vnode* vnode;
        size_t f_pos;                  // 讀寫位置
        struct file_operations* f_ops;
        int flags;
        int ref_count;                 // 新增：引用計數
    };
    ```
    - 由於 `fork()` 會使多個 File Descriptor 指向同一個 `struct file` (共享 `f_pos`)，我們必須為其加上引用計數 (`ref_count`)，以防止其中一個 Process 關閉檔案時直接將記憶體釋放。

### Process 生命週期中的 VFS 管理 (Lifecycle Integration)
#### `thread_create` 於 kernel/src/thread.c
- 新執行緒建立時預設繼承 rootfs->root 作為工作目錄與根目錄
- 防呆提醒： 分配新的 task_struct 後，必須使用 memset 將 fd_table 整個陣列清零（設為 NULL）。否則裡面會有隨機的垃圾值，會使後續 sys_open 尋找空閒插槽 (即 !fd_table[i]) 時出現誤判而失敗。
``` C
struct task_struct* thread_create(void (*threadfn)()) {
    struct task_struct* task = kmalloc(sizeof(struct task_struct));
    // ... 現有的分配與初始化 ...

    // 初始化 VFS 狀態
    if (rootfs) {
        task->cwd = rootfs->root;
        task->root = rootfs->root;
    } else {
        task->cwd = NULL;
        task->root = NULL;
    }
    strcpy(task->cwd_path, "/");
    
    // 關鍵防呆：使用 memset 將整個 fd_table 設為 0
    memset(task->fd_table, 0, sizeof(task->fd_table));

    // ... enqueue & return ...
}
```


#### `do_fork` 於 kernel/src/thread.c
- child 必須完整複製 parent 的 VFS 狀態，包含 `cwd_path` 的字串拷貝以及 `fd_table` 的繼承
    - `cwd_path` copy：使用 strcpy 複製 parent 的 `cwd_path`
    - `fd_table` 與 `ref_count`：子進程複製父進程的 `fd_table` 指標，並且凡是有效開啟的 `struct file`，其 `ref_count` 都要遞增 1。
        - 每個 thread 有自己的 `fd_table` entries，但可能跟 parent 或其他 thread 指向同一個 `struct file`
``` c
long do_fork(struct trap_frame *tf) {
    // ... 分配子執行緒、複製實體記憶體與 VMAs ...

    struct task_struct *parent = get_current();
    
    // 複製當前工作目錄與根目錄
    child->cwd = parent->cwd;
    child->root = parent->root;
    
    // 關鍵複製：使用 strcpy 拷貝路徑字串
    strcpy(child->cwd_path, parent->cwd_path);

    // 複製 File Descriptor Table 並增加引用計數
    for (int i = 0; i < 16; i++) {
        child->fd_table[i] = parent->fd_table[i];
        if (child->fd_table[i]) {
            child->fd_table[i]->ref_count++;
        }
    }

    // ... 其餘 fork 初始化與返回 ...
}

```

#### `kill_zombies` 與 `do_waitpid` 於 kernel/src/thread.c
在釋放 task_struct 記憶體之前，必須遞減其所有開啟檔案的 reference count
``` c
// kill_zombies
// Clean up open files
for (int i = 0; i < 16; i++) {
    if (zombie_to_free->fd_table[i]) {
        vfs_close(zombie_to_free->fd_table[i]);
        zombie_to_free->fd_table[i] = NULL;
    }
}

// do_waitpid
// Clean up open files
for (int i = 0; i < 16; i++) {
    if (curr->fd_table[i]) {
        vfs_close(curr->fd_table[i]);
        curr->fd_table[i] = NULL;
    }
}
```

### syscall.c
負責擷取出現 current thread 的資訊並找分配 fd_table entry 和 open file object



## Basic 4

## Advanced 1
## Advanced 2



