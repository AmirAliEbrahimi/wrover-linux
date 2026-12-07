# ESP32 (xtensa FDPIC) busybox fragment, on top of nugget-linux's NOMMU base
# FDPIC: programs run in place from the ROMfs in flash; -mauto-litpools keeps
# literal pools in reach of l32r in big functions
CONFIG_EXTRA_CFLAGS="-mfdpic -mauto-litpools"
CONFIG_EXTRA_LDFLAGS="-Wl,-z,stack-size=16384"
# Serial console: line editing, history, tab completion, \u@\h prompts
CONFIG_FEATURE_EDITING=y
CONFIG_FEATURE_EDITING_MAX_LEN=512
CONFIG_FEATURE_EDITING_HISTORY=64
CONFIG_FEATURE_TAB_COMPLETION=y
# A small editor and a pager
CONFIG_VI=y
CONFIG_FEATURE_VI_MAX_LEN=256
CONFIG_FEATURE_VI_COLON=y
CONFIG_FEATURE_VI_SEARCH=y
CONFIG_FEATURE_VI_USE_SIGNALS=y
CONFIG_MORE=y
# Poking at the SoC: registers (devmem), memory dumps, timing
CONFIG_DEVMEM=y
CONFIG_HEXDUMP=y
CONFIG_TIME=y
CONFIG_HOSTNAME=y
CONFIG_FEATURE_EDITING_FANCY_PROMPT=y
