#!/bin/zsh
# 安装、卸载或查看 macOS WL83 USB 接管服务（com.sila.ac792.wl83-capture）
set -euo pipefail

here=${0:A:h}
label="com.sila.ac792.wl83-capture"
helper_src="$here/jl_host_probe"
plist_src="$here/$label.plist"
helper_dest="/Library/PrivilegedHelperTools/$label"
plist_dest="/Library/LaunchDaemons/$label.plist"
req_path="/tmp/$label.port-v2.request"
ack_path="/tmp/$label.port-v2.ack"

action="${1:-install}"

require_root() {
    if [[ "$(id -u)" != "0" ]]; then
        print -u2 "请使用 sudo 运行此操作：sudo $0 $action"
        exit 2
    fi
}

case "$action" in
    install)
        require_root
        [[ -f "$helper_src" ]] || { print -u2 "缺少程序：$helper_src"; exit 1; }
        [[ -f "$plist_src" ]] || { print -u2 "缺少配置：$plist_src"; exit 1; }
        codesign --verify --strict "$helper_src"
        plutil -lint "$plist_src" >/dev/null
        launchctl bootout "system/$label" >/dev/null 2>&1 || true
        install -d -o root -g wheel -m 0755 /Library/PrivilegedHelperTools
        install -o root -g wheel -m 0755 "$helper_src" "$helper_dest"
        install -o root -g wheel -m 0644 "$plist_src" "$plist_dest"
        launchctl enable "system/$label"
        launchctl bootstrap system "$plist_dest"
        launchctl kickstart -k "system/$label"
        print "已安装并启动 $label"
        ;;
    uninstall)
        require_root
        launchctl bootout "system/$label" >/dev/null 2>&1 || true
        rm -f "$helper_dest" "$plist_dest" "$req_path" "$ack_path"
        print "已卸载 $label"
        ;;
    status)
        helper_exists="no"
        plist_exists="no"
        service_running="no"
        sha_match="no"
        [[ -f "$helper_dest" ]] && helper_exists="yes"
        [[ -f "$plist_dest" ]] && plist_exists="yes"
        if launchctl print "system/$label" >/dev/null 2>&1; then
            service_running="yes"
        fi
        if [[ -f "$helper_dest" && -f "$helper_src" ]]; then
            local_sha=$(shasum -a 256 "$helper_src" | awk '{print $1}')
            installed_sha=$(shasum -a 256 "$helper_dest" | awk '{print $1}')
            [[ "$local_sha" == "$installed_sha" ]] && sha_match="yes"
        fi
        print "helper_installed=$helper_exists plist_installed=$plist_exists service_running=$service_running sha_match=$sha_match"
        ;;
    *)
        print -u2 "用法: $0 [install|uninstall|status]"
        exit 1
        ;;
esac
