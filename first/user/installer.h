// installer.h - 图形化安装器入口
#ifndef INSTALLER_H
#define INSTALLER_H

// 若目标盘未安装标记, 进入图形安装向导并把系统写入硬盘, 然后重启 (不返回)。
//
// weak 声明的现状说明 (与历史注释不同, 请以此为准):
//   所谓"第一遍链接 <-> 第二遍链接"的两遍链接机制**当前并不存在** —— 构建链
//   (kernel_build.py / CMakeLists.txt) 没有任何地方汇编 boot/install_payload.asm,
//   工作区也没有它 %include 的 install_inc.inc。因此 installer.c 实际是被编译进来的
//   唯一定义方, 这个 weak 只是让"缺了 installer.c"的构型仍能链接。
//
//   真正未解决的依赖在 installer.c 内部: install_image / install_image_size
//   也只由那个未被汇编的 .asm 提供。它们同样已声明为 weak, 并在缺失时由
//   installer_run() 打印明确诊断后停机 (而不是让内核链接失败, 也不是启动一个
//   看起来正常的未安装系统)。
//
//   恢复安装器的前提: 构建链要生成 install_inc.inc 并汇编该 .asm, 同时解决
//   "image.img 已是 4GB 稀疏镜像, 无法整体 incbin 进内核"这一根本矛盾。
void installer_run(void) __attribute__((weak));

#endif // INSTALLER_H
