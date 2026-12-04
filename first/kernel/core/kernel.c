// kernel.c - 内核主函数: 初始化图形/键盘/磁盘/用户, 进入图形化用户管理
#include "vga.h"
#include "kb.h"
#include "user.h"
#include "app.h"
#include "mouse.h"
#include "io.h"
#include "idt.h"
#include "driver.h"
#include "lang.h"
#include "kheap.h"
#include "proc.h"
#include "installer.h"
#include "layout.h"
#include "ata.h"
#include "gdt.h"
#include "syscall.h"
#include "paging.h"
#include "pmm.h"        // 物理页帧分配器 (Linuxulator 等用户内存分配)
#include "mm_watermark.h"   // K1-T2: 内存水位与 OOM
#include "arch_timer.h"     // K2-T3: 定时源探测
#include "sec_wx.h"         // K3-T2: W^X 策略
#include "sched.h"
#include "elf.h"
#include "linux.h"
#include "vfs.h"
#include "vfs_mount.h"      // K4-T4 全局挂载表
#include "vfs_quota.h"      // K4-T5 配额阈值
#include "diag_dump_read.h" // K4-T1 转储读回
#include "blkdev.h"         // M0-T4 块设备抽象
#include "part.h"           // M0-T5 分区表解析
#include "hello_elf.h"
#include "hello_c_elf.h"   // 由 tools/build_userland.py 生成的用户态程序 (Phase 1)
#include "gui_demo_elf.h"  // Phase 2: ring3 GUI 客户端
#include "terminal_elf.h"  // Phase 2 收尾: ring3 终端 (迁移后的内置 App)
#include "sysgui.h"        // Phase 2: 内核图形服务器
#include "linux_blob.h"    // T6.5: Chrome 资产清单来源
#include "linux_ld.h"      // T6.5: 动态装载上下文
#include "x11_server.h"    // T6.5: 内置 X11 服务器
#include "x11_channel.h"   // T6.5: X11 显示通道泵
#include "port.h"          // P0.7: 端口命名空间
#include "ramfs.h"
#include "syslog.h"
#include "init_stage.h"     // 内核日志/审计
#include "config.h"     // 系统配置
#include "watchdog.h"   // 看门狗/故障监测
#include "crypto.h"     // 数据加密 (供应用层使用)

// P0.7: port.c 的弱钩子在此被强符号覆盖, 使 [PORT] 事件行进入日志与串口
static void serial_puts(const char* s);
void port_platform_log(int level, const char* msg) {
    syslog(level, "%s", msg);
    serial_puts((char*)msg);
    serial_puts("\r\n");
}

// 串口输出 (便于 -nographic 无窗口验证)
// 初始化 COM1: 9600 8N1, 使能 FIFO, 关闭 IRQ。
// 关键: 必须在首次 serial_putc 前调用, 否则部分 BIOS(QEMU/VMware 虚拟 UART)
// 的 LSR 可能不置位 THRE, 导致下方死等 -> 卡在 vga_init 之前 -> 黑屏。
static void serial_init(void) {
    outb(0x3F8 + 1, 0x00);          // IER = 0 (关中断)
    outb(0x3F8 + 3, 0x80);          // LCR: DLAB=1
    outb(0x3F8 + 0, 0x0C);          // DLL = 12 -> 9600 baud
    outb(0x3F8 + 1, 0x00);          // DLM = 0
    outb(0x3F8 + 3, 0x03);          // LCR: 8N1, DLAB=0
    outb(0x3F8 + 2, 0xC7);          // FCR: 使能 FIFO, 清收发, 14 字节阈值
    outb(0x3F8 + 4, 0x0B);          // MCR: DTR+RTS+OUT2
}

// 带超时输出单字符: 最多等 ~0x2000 次轮询, 超时则丢弃, 绝不死锁。
static void serial_putc(char c) {
    for (unsigned i = 0; i < 0x2000; ++i) {
        if (inb(0x3FD) & 0x20) {    // THRE 空
            outb(0x3F8, (uint8_t)c);
            return;
        }
    }
    // 超时: 不再等待, 避免 VMware 无串口设备时卡死黑屏
}

static void serial_puts(const char* s) {
    for (; *s; ++s) serial_putc(*s);
}

// ---- ring3 用户进程启动辅助 (Phase 1/2) ----
// 载入内嵌 ELF 到用户空间 (USER_CODE_BASE) 并创建独立地址空间的 ring3 进程。
// 注意: elf_load 写的是当前 (内核) 页表; 必须紧跟 sched_create_user_process 完成
// 克隆, 否则下一个程序会覆盖前一个在 0x20020000 处的映射。
static int launch_ring3(const char* name, const unsigned char* elf, unsigned elf_size) {
    uint64_t entry = elf_load(elf, elf_size);
    if (!entry) {
        serial_puts("kernel_main: ELF load FAILED: ");
        serial_puts(name); serial_puts("\r\n");
        return -1;
    }
    serial_puts("kernel_main: ");
    serial_puts(name);
    serial_puts(" entry=0x");
    char hex[17];
    for (int i = 15; i >= 0; i--) hex[15 - i] = "0123456789ABCDEF"[(entry >> (i * 4)) & 0xF];
    hex[16] = 0;
    serial_puts(hex);

    int pid = sched_create_user_process(entry, USER_STACK_TOP, name);
    if (pid >= 0) {
        serial_puts(" pid=");
        char pbuf[12]; int pn = 0, pv = pid;
        if (pv == 0) pbuf[pn++] = '0';
        while (pv > 0) { pbuf[pn++] = (char)('0' + pv % 10); pv /= 10; }
        for (int i = 0, j = pn - 1; i < j; i++, j--) { char c = pbuf[i]; pbuf[i] = pbuf[j]; pbuf[j] = c; }
        pbuf[pn] = 0;
        serial_puts(pbuf); serial_puts("\r\n");
        syslog(SYSLOG_INFO, "ring3: '%s' started pid=%d", name, pid);
    } else {
        serial_puts(" FAILED\r\n");
        syslog(SYSLOG_WARN, "ring3: '%s' creation failed", name);
    }
    return pid;
}

// 由 WM 调用: 按名称派生一个 ring3 用户进程 (迁移后的 App 经此启动, 而非内核内置)。
// 持有内嵌 ELF; 目前识别 "terminal"。可随 Phase 2 收尾扩展更多程序。
void kernel_spawn_userland(const char* name) {
    const unsigned char* elf = 0;
    unsigned int elf_size = 0;
    if (name) {
        // 简易字符串比较: 识别 "terminal"
        const char* t = "terminal";
        int ok = 1;
        for (int i = 0; ; i++) {
            if (t[i] != name[i]) { ok = 0; break; }
            if (t[i] == 0) break;
        }
        if (ok) { elf = terminal_elf; elf_size = terminal_elf_size; }
    }
    if (elf) launch_ring3(name, elf, elf_size);
    else serial_puts("kernel_spawn_userland: unknown program\r\n");
}

__attribute__((noreturn))
void kernel_main(void* multiboot_info) {
    (void)multiboot_info;

    int selftest_failed = 0;

    serial_init();
    serial_puts("kernel_main: init kernel heap\r\n");
    init_stage_begin(INIT_STAGE_HEAP);
    kheap_init();            // 先初始化堆: gfx_init (vga 驱动) 需 kmalloc 分配后台缓冲
    init_stage_end(INIT_STAGE_HEAP);
    serial_puts("kernel_main: init GDT/TSS (user segments)\r\n");
    init_stage_begin(INIT_STAGE_GDT_SYSCALL);
    gdt_init();              // 用户态 GDT 段 + TSS (ring3/syscall 地基)
    serial_puts("kernel_main: init syscall mechanism\r\n");
    syscall_init();          // syscall/sysret + MSR 配置
    init_stage_end(INIT_STAGE_GDT_SYSCALL);
    serial_puts("kernel_main: init paging\r\n");
    init_stage_begin(INIT_STAGE_PAGING);
    paging_init();           // 页表抽象层 (阶段 1)
    init_stage_end(INIT_STAGE_PAGING);
    // K3-T2: 注册 W^X 策略（NXE/WP 由 K3-T1 在引导期置位）
    paging_set_wx_policy(wx_check);
    // W^X 启用: 用户 ELF 现为 RX(5)+RW(6) 双段, elf_load 两遍加载收敛权限,
    // 代码页可执行不可写, 数据页可写不可执行 (NX)。
    if (wx_init(1) != 0) serial_puts("[degrade] feature=wx reason=unsupported\r\n");
    {
        char wxb[64];
        wx_status(wxb, sizeof wxb);
        serial_puts("[sec] ");
        serial_puts(wxb);
    }
    init_stage_begin(INIT_STAGE_PMM);
    pmm_init();              // 物理页帧分配器 (用户进程物理内存)

    // 读取引导器 e820 检测到的真实物理内存总量 (存于低内存 0x6420/0x6424, 4GB 恒等映射)。
    // UEFI 与 El Torito(ISO) 路径没有 e820, 引导器把该槽位显式写 0 (uefi/main.c:175,
    // iso_boot.asm:95)。pmm 是真实帧分配器: 总量未知时它一律拒绝分配 (返回 0),
    // 用户进程将无法加载 —— 因此这里按 phys_mem_total_bytes() 的既有约定回退到
    // 默认 256MB。pmm 的保留区 (低端 1MB/内核镜像/MicroPython GC 堆 16-24MB/内核堆
    // 窗口 24MB-448MB/内核栈/512MB-1GB 恒等 user 区/3-4GB MMIO) 使得该上限只放出
    // 内核镜像末端~16MB 之间的空闲帧, 即便实际内存更小也不会交出不存在或被占用的帧。
    {
        volatile uint32_t* mlo = (volatile uint32_t*)0x6420;
        volatile uint32_t* mhi = (volatile uint32_t*)0x6424;
        uint64_t total = (uint64_t)mlo[0] | ((uint64_t)mhi[0] << 32);

        if (total < 64ULL * 1024 * 1024) total = 256ULL * 1024 * 1024;  // 检测失败: 回退默认值
        pmm_set_phys_total(total);
    }
    init_stage_end(INIT_STAGE_PMM);
    mm_watermark_init(pmm_total_frames());

    serial_puts("kernel_main: init drivers\r\n");
    init_stage_begin(INIT_STAGE_DRIVERS);
    drv_init_all();          // 注册并自动初始化全部内置驱动 (vga/kb/mouse/ata/serial/idt/pic/pit)
    init_stage_end(INIT_STAGE_DRIVERS);
    blkdev_init();           // M0-T4: ATA 块设备抽象（不加缓存）
    blkdev_selftest();       // 真实读 LBA0，只读不改镜像
    part_selftest();         // M0-T5: 分区表探测（raw/mbr/gpt）
    timer_init();            // K2-T3: HPET/LAPIC 探测; 默认 PIT 驱动调度
#if defined(FSOS_TIMER_LAPIC) && FSOS_TIMER_LAPIC
    // 可选: 编译期启用 LAPIC 周期定时器 (需 BIOS/UEFI 提供可用 LAPIC)。
    // 失败时保持 PIT, 不会双源 tick。
    if (timer_use_lapic() != 0)
        serial_puts("[degrade] feature=lapic-timer reason=init-failed; using PIT\r\n");
#endif

    // ---- 安装路由: 目标盘无 "PSB1" 标记则进入图形安装器, 装完重启 (不返回) ----
    {
        uint8_t mbuf[512];
        int installed = (ata_probe() == 0 &&
                         ata_read_sectors(DISK_SECTORS - 1, 1, mbuf) == 0 &&
                         mbuf[0] == 'P' && mbuf[1] == 'S' &&
                         mbuf[2] == 'B' && mbuf[3] == '1');
        if (!installed) {
            serial_puts("kernel_main: not installed -> installer\r\n");
            if (installer_run) installer_run();   // 图形化安装, 结束后重启, 不会返回
        }
        serial_puts("kernel_main: system installed, continue boot\r\n");
    }

    serial_puts("kernel_main: load users\r\n");
    user_init();
    serial_puts("kernel_main: init process table\r\n");
    proc_init();
    serial_puts("kernel_main: init ramfs (stage 4)\r\n");
    ramfs_init();
    ramfs_load("hello.elf", hello_elf, hello_elf_size);  // 预置 ELF 供 SYS_SPAWN
    // 供 ring3 用户程序读取的演示文件 (SYS_OPEN 走 ramfs)
    { static const char demo_txt[] = "hello from FSOS ramfs!\n";
      ramfs_load("hello.txt", demo_txt, (int)(sizeof(demo_txt) - 1)); }
    serial_puts("kernel_main: init scheduler (stage 2)\r\n");
    init_stage_begin(INIT_STAGE_SCHED);
    sched_init();            // 抢占式内核线程调度器
    init_stage_end(INIT_STAGE_SCHED);
    // T6.5: Chrome 资产清单 / 动态装载 / X11 通道 (清单缺失仅告警, 不阻断启动)
    serial_puts("kernel_main: init chrome assets + x11 channel\r\n");
    if (linux_blob_manifest_load() != 0)
        syslog(SYSLOG_WARN, "[kernel] Chrome 资产清单缺失/损坏, 运行时降级");
    linux_ld_reset();
    x11_server_init();
    x11_channel_init();
    serial_puts("kernel_main: init language runtimes\r\n");
    lang_init();          // 注册 Python/C/C++/Java 运行时 (惰性, 不启动)
#ifdef FSOS_SCHED_SELFTEST
    // 仅调试: 创建 2 个测试线程验证多线程切换 (默认不定义 FSOS_SCHED_SELFTEST,
    // 生产启动路径不执行 —— 该自检会空转 2×8×3000000 次并刷 COM1)。
    serial_puts("kernel_main: create test threads\r\n");
    sched_run_test();
#endif

    // ---- Linuxulator: 注入演示 ELF 并 (可选) 自检 ----
    serial_puts("kernel_main: Linuxulator demo ELF\r\n");
    linux_ensure_hello();

    // Linux 风格 VFS (阶段1): 在扁平磁盘 FS 之上建立 /bin /etc /home/root 等标准树
    serial_puts("kernel_main: init VFS (Linux-style)\r\n");
    init_stage_begin(INIT_STAGE_VFS);
    vfs_init();
    init_stage_end(INIT_STAGE_VFS);
    // K4-T1/T4/T5: 转储自检 / 空挂载表 / 配额阈值（依赖未冻结时明确降级）
    vfs_mount_init();
    vfs_quota_init();
    dump_scan();

    // ---- 三大支柱核心子系统初始化 (安全/稳定/自由度) ----
    serial_puts("kernel_main: init config/syslog/watchdog\r\n");
    init_stage_begin(INIT_STAGE_CONFIG_SYSLOG);
    config_init();              // 自由度: 加载 /etc/fsos.conf
    mm_watermark_reload();      // K1-T2: 水位来源 /etc/fsos.conf
    syslog_init();              // 稳定/安全: 环形日志
    watchdog_init();            // 稳定: 故障监测
    init_stage_end(INIT_STAGE_CONFIG_SYSLOG);
    sysgui_init();              // Phase 2: ring3 图形服务器
    port_init();                // P0.7: 端口命名空间 (101..65535 网络 / 1..100 控制 / 1 终端)
    syslog(SYSLOG_INFO, "FSOS: kernel boot complete, config=%d keys", config_count());
    // K3-T6: 可选能力未实施（D-Q7），只登记状态, 不伪造熵/CR3 证据。
    serial_puts("[sec] kaslr=off reason=non-pic\r\n");
    serial_puts("[sec] kpti=off\r\n");

    // 网络: 绑定已注册的网卡 (drv_init_all 里枚举 PCI 得到 e1000) 并起协议栈
    {
        extern int net_init(void);
        int nr = net_init();
        serial_puts(nr == 0 ? "kernel_main: net ready\r\n"
                            : "kernel_main: net unavailable (no NIC)\r\n");
    }
    // 蓝牙: 异步探测 HCI H4 (COM2)，桌面循环推进，无设备不伪造成功。
    {
        extern int bt_init(void);
        int br = bt_init();
        serial_puts(br == 0 ? "kernel_main: bluetooth probe started\r\n"
                            : "kernel_main: bluetooth unavailable\r\n");
    }
    // VFS 冒烟自检 (串口输出, 便于无窗口验证): 列根目录 + 写读往返 + stat
    {
        char sb[1024];
        vfs_stat_t st;
        int n = vfs_getdents("/", "/", sb, sizeof sb);
        int ofd = vfs_open("/", "/tmp/vfs_selftest.txt", VFS_O_CREAT|VFS_O_WRONLY|VFS_O_TRUNC, 0644);
        int wrote = (ofd >= 0) ? (int)vfs_write(ofd, "vfs-ok\n", 7) : -1;
        if (ofd >= 0) vfs_close(ofd);
        char rb[16]; int r = 0;
        int ofd2 = vfs_open("/", "/tmp/vfs_selftest.txt", VFS_O_RDONLY, 0);
        if (ofd2 >= 0) { r = (int)vfs_read(ofd2, rb, 15); if (r>15) r=15; rb[r>0?r:0]=0; vfs_close(ofd2); }
        int stok = vfs_stat("/", "/tmp/vfs_selftest.txt", &st);
        static const char want[7] = {'v','f','s','-','o','k','\n'};
        int match = (r==7); for (int i=0;i<7;i++) if (rb[i]!=want[i]) match=0;
        int pass = (n>0 && wrote==7 && match && stok==0);
        serial_puts(pass ? "vfs: SELFTEST PASS\r\n" : "vfs: SELFTEST FAIL\r\n");
    }

    // 旧 mini-shell 自检同步捕获输出，不能测试现在的异步 BusyBox 接口。
    // 此处尚未开中断：启动进程后立即读输出会误报失败，后续命令还会
    // 污染第一个进程的 stdin。BusyBox 功能应在调度运行后单独验收。
    serial_puts("[shell-selftest] status=skip reason=legacy-sync-shell-retired\r\n");
    // Linuxulator 自检保持关闭: 它依赖 ring3 用户页表的正确性 (页帧/共享页),
    // 原先因 ring3 用户页表缺陷导致 #GP/#PF 停机而暂停。本轮内存/页表修复
    // (pmm 真实位图帧取代内核堆伪帧 + clone 逐页复制用户页 + elf 共享页去重)
    // 正是针对该类缺陷, 但尚未在 QEMU/VMware 上做运行回归, 故仍不启用。
    // 回归通过后取消下一行注释即可重新开启。
    // linux_selftest();

    // 阶段 3 / Phase 2: 启动 ring3 用户进程 (各自独立地址空间 + 独立内核栈)。
    // 用户态异常由 idt_dispatch 做故障隔离 (只杀进程, 不拖垮内核)。
    // 注: 开机只跑"非可视"的 CLI 自测 (跑完即退出), 不自动弹出任何窗口。
    //   gui_demo / terminal 这类会创建可见窗口的 ring3 程序改为由桌面图标/菜单
    //   按需启动, 避免开机就出现多个无关窗口、并减少后台每帧 commit 带来的卡顿。
    serial_puts("kernel_main: launch ring3 userland programs\r\n");
    launch_ring3("userland", hello_c_elf, hello_c_elf_size);   // CLI: 堆/文件/spawn/wait (非可视, 跑完退出)


    serial_puts("kernel_main: enter GUI\r\n");

    // 启动成功魔数: 写固定物理地址 0x7A00 (loader 第二段低区止于 0x5EFF,
    // 引导扇区在 0x7C00, 此间隙空闲), 供外部验证器(bootcheck)检测内核已到达 GUI。
    // 与符号布局无关, 避免地址随代码体积漂移。
    {
        // 启动成功魔数: 写固定物理地址 0x7A00 (仅作弱信号, 该地址可能被运行期清零,
        // 非权威判定)。权威判定由 COM1 哨兵字符串完成 (见下方 serial_puts)。
        volatile uint32_t* p = (volatile uint32_t*)(uintptr_t)0x7A00;
        *p = 0x424F4F54;   // 'BOOT'
    }
    // 保持原来的安全开中断边界：驱动、调度、服务与用户进程均已初始化。
    __asm__ volatile("sti");

    // K0-T3: 在安全 STI 之后检测真实 PIT IRQ tick, 保留哨兵前的阻塞门禁。
    // 自检内部不自行开中断；移到这里避免把尚未启用的 IRQ0 误判为超时。
    {
        extern int selftest_run(void);
        selftest_failed = (selftest_run() != 0);
        if (selftest_failed) serial_puts("kernel_main: SELFTEST BLOCKED\r\n");
    }

    // 权威启动哨兵: bootcheck.py 抓 COM1 即可判定内核已到达 GUI, 比 RAM 魔数可靠。
    if (!selftest_failed) serial_puts("FSOS_BOOT_OK\r\n");

    // 图形化登录 + 用户管理
    app_run();

    while (1) {
        __asm__ volatile ("hlt");
    }
}
