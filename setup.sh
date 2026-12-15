#!/bin/bash
# Single customer entry point; internal scripts retain their existing behavior.
set -u
TOP=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P) || exit 1
case ${LC_ALL:-${LC_MESSAGES:-${LANG:-en}}} in zh*) CHINESE=1;; *) CHINESE=0;; esac
say() { if (( CHINESE )); then printf '%s\n' "$1"; else printf '%s\n' "$2"; fi; }
case ${1:-} in
 -h|--help)
  printf 'Usage: sudo bash setup.sh\n'
  say '菜单：1 安装，2 卸载，3 修复，4 收集日志，0 退出。' 'Menu: 1 Install, 2 Uninstall, 3 Repair, 4 Collect logs, 0 Exit.'
  exit 0;;
 '') ;;
 *) printf '[HwsClassic] Usage: sudo bash setup.sh\n' >&2;exit 2;;
esac
if [[ $(id -u) != 0 ]]; then
 say '[HwsClassic] 请运行 sudo bash setup.sh；没有 sudo 时请使用 root 账户。' '[HwsClassic] Run sudo bash setup.sh, or use a root account if sudo is unavailable.' >&2
 exit 1
fi
run_action() {
 local script=$1 rc
 shift
 if [[ ! -f $TOP/scripts/$script ]]; then
  say '[HwsClassic] 缺少安装文件，请重新解压完整驱动包。' '[HwsClassic] Missing installer files. Extract the complete package again.' >&2
  return 1
 fi
 bash "$TOP/scripts/$script" "$@"
 rc=$?
 if (( rc == 0 )); then
  say '[HwsClassic] 操作完成。' '[HwsClassic] Operation completed.'
 else
  say "[HwsClassic] 操作失败，返回码=$rc。请保留上方报错和日志。" "[HwsClassic] Operation failed, status=$rc. Keep the error output and logs."
 fi
 return "$rc"
}
while :; do
 printf '\n========== HwsClassic ==========\n'
 say '1. 安装驱动' '1. Install driver'
 say '2. 卸载驱动' '2. Uninstall driver'
 say '3. 修复/重新安装驱动' '3. Repair / reinstall driver'
 say '4. 收集诊断日志' '4. Collect diagnostic logs'
 say '0. 退出' '0. Exit'
 say '请选择 [0-4]：' 'Select [0-4]:'
 IFS= read -r choice || exit 0
 case $choice in
  1|3)
   say '请先关闭 OBS、系统相机及其他采集程序。' 'Close OBS, camera applications and other capture programs first.'
   say '请选择安装方式（请按技术支持的指导选择）：' 'Select the installation mode advised by technical support:'
   say '1. DKMS 安装' '1. DKMS installation'
   say '2. 普通安装' '2. Standard installation (without DKMS)'
   say '3. 麒麟兼容安装' '3. Kylin compatibility installation'
   say '0. 返回主菜单' '0. Back to main menu'
   IFS= read -r mode_choice || exit 0
   case $mode_choice in
    1) mode_arg=--dkms;;
    2) mode_arg=--manual;;
    3) mode_arg=--kylin;;
    0) continue;;
    *) say '[HwsClassic] 输入无效，本次操作已取消。' '[HwsClassic] Invalid selection; operation cancelled.';continue;;
   esac
   say '是否允许自动安装缺少的依赖？需要网络。[y/N]' 'Allow automatic installation of missing dependencies? Network required. [y/N]'
   IFS= read -r deps || exit 0
   case $deps in
    y|Y|yes|YES) run_action hws-install.sh "$mode_arg" --install-deps || :;;
    ''|n|N|no|NO) run_action hws-install.sh "$mode_arg" || :;;
    *) say '[HwsClassic] 输入无效，本次操作已取消。' '[HwsClassic] Invalid response; operation cancelled.';;
   esac;;
  2)
   say '请先关闭所有采集程序；卸载成功后才会删除驱动文件。' 'Close all capture programs. Package files are removed only after the driver unloads.'
   run_action hws-uninstall.sh || :;;
  4) run_action collect-log.sh || :;;
  0) exit 0;;
  *) say '[HwsClassic] 请输入 0 到 4。' '[HwsClassic] Enter a number from 0 to 4.';;
 esac
done
