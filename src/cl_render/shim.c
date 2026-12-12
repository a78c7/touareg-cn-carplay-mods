/*
 * SPDX-License-Identifier: CC-BY-NC-SA-4.0
 * Derived from fifthBro/mh2p-cluster; licensed under CC BY-NC-SA 4.0
 * (https://creativecommons.org/licenses/by-nc-sa/4.0/).
 */

/* cl_render 公共 ARM EABI 辅助函数与 QuickJS 桩：直接复用 src/common/aeabi_shim.h */
#define AEABI_SHIM_WITH_FLOAT 1
#define AEABI_SHIM_WITH_MALLOC_USABLE 1
#include "aeabi_shim.h"
