#pragma once
// Flash operations suspend the caches used by the LCD bounce-buffer feeders.
void fold_scan_guard_init(void);
void fold_scan_guard_enter(void);
void fold_scan_guard_leave(void);
