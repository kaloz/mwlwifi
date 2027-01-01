/* SPDX-License-Identifier: GPL-2.0-only */
/* Compatibility between the kernel/mac80211 versions the driver supports.
 * The minimum is 6.18 (OpenWrt builds against mac80211 backports, where
 * LINUX_VERSION_CODE is the base kernel's, e.g. 6.12 with backports 6.18).
 */

#ifndef _MWL_COMPAT_H_
#define _MWL_COMPAT_H_

#include <linux/hrtimer.h>
#include <linux/slab.h>
#include <linux/version.h>

/* kmalloc_obj() and kzalloc_obj() appeared in 7.0 (OpenWrt also carries
 * them in its 6.12 tree); only the form with the default GFP_KERNEL is
 * provided here.
 */
#ifndef kmalloc_obj
#define kmalloc_obj(P)	kmalloc(sizeof(P), GFP_KERNEL)
#endif
#ifndef kzalloc_obj
#define kzalloc_obj(P)	kzalloc(sizeof(P), GFP_KERNEL)
#endif
#ifndef kzalloc_objs
#define kzalloc_objs(P, S)	kcalloc(sizeof(P), (S), GFP_KERNEL)
#endif

#ifndef devm_kzalloc_objs
#define devm_kzalloc_objs(D, P, S)	devm_kcalloc(D, sizeof(P), (S), GFP_KERNEL)
#endif

#endif /* _MWL_COMPAT_H_ */
