# write_uefi_vmx.py - 已废弃 (superseded), 本文件不再可执行。
#
# 历史: 本工具曾在第 4 行写死单机路径
#   out_dir = r"E:\project\clion\project_system\output"
# 用于手写一份 ASCII-only 的 FSOS_UEFI.vmx。该职责已由跨平台打包器接管:
#
#   生成 UEFI 磁盘 + vmdk + VMX:  python first/tools/fsos.py pack --uefi --vmdk
#   (实现: first/tools/pack_uefi.py, 内部调用 make_uefi_disk.py 与 qemu-img,
#    产物落在 first/output/Auto/FSOS_UEFI.{vmdk,vmx})
#
# 全仓检索确认没有任何构建/打包/验证脚本引用本文件 (仅 PROJECT_ANALYSIS.md 提到它),
# 故只保留这条说明, 不再保留那份绑定单机路径的实现。
