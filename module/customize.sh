#!/system/bin/sh
# Standard Magisk / KernelSU / APatch customize.sh
SKIPUNZIP=0

ui_print "- Installing LYB FG Douyin Guard (lybfg_douyin_fix)"
if [ "$ARCH" != "arm64" ]; then
  abort "! This module requires arm64-v8a device."
fi

set_perm_recursive "$MODPATH" 0 0 0755 0644
CFG_DIR="/data/adb/lybfg_douyin_fix"
if [ ! -f "$CFG_DIR/packages.txt" ] && [ -f "$MODPATH/packages.example.txt" ]; then
  mkdir -p "$CFG_DIR"
  cp "$MODPATH/packages.example.txt" "$CFG_DIR/packages.txt"
  chmod 0644 "$CFG_DIR/packages.txt"
  ui_print "- Created default config: $CFG_DIR/packages.txt"
fi
ui_print "- Done. Reboot to activate Zygisk module."
ui_print "- Hot bypass: touch /data/local/tmp/lybfg_fix.off"
