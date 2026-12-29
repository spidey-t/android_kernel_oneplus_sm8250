#include <linux/compiler.h>
#include <linux/version.h>
#ifdef CONFIG_KSU_SUSFS
#include <linux/susfs_def.h>
#endif
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 11, 0)
#include <linux/sched/signal.h>
#endif
#include <linux/slab.h>
#include <linux/task_work.h>
#include <linux/thread_info.h>
#include <linux/seccomp.h>
#include <linux/printk.h>
#include <linux/sched.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h>
#include <linux/uidgid.h>

#include "policy/app_profile.h"
#include "policy/allowlist.h"
#include "policy/app_profile.h"
#include "hook/setuid_hook.h"
#include "klog.h" // IWYU pragma: keep
#include "manager/manager_identity.h"
#include "selinux/selinux.h"
#include "infra/seccomp_cache.h"
#include "supercall/supercall.h"
#include "hook/hook_manager.h"
#include "feature/kernel_umount.h"
#include "compat/kernel_compat.h"

#ifdef CONFIG_KSU_SUSFS
extern struct work_struct susfs_extra_works;

static inline void ksu_handle_extra_susfs_work(void)
{
	if (!work_pending(&susfs_extra_works))
		schedule_work(&susfs_extra_works);
}

static int handle_zygote_next_setresuid(uid_t new_uid)
{
	/* Check if spawned process is isolated service first, and force to do umount if so */
	if (is_isolated_process(new_uid)) {
		susfs_set_current_proc_no_su();
		susfs_set_current_proc_umounted();
		susfs_set_current_proc_umounted_for_zygote_next();
		goto do_susfs_work;
	}

	if (unlikely(is_uid_manager(new_uid))) {
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
		if (current->seccomp.mode == SECCOMP_MODE_FILTER && current->seccomp.filter) {
			ksu_seccomp_allow_cache(current->seccomp.filter, __NR_reboot);
		}
#else
		disable_seccomp();
#endif

#ifdef KSU_KPROBES_HOOK
		ksu_set_task_tracepoint_flag(current);
#endif

		pr_info("install fd for manager: %d\n", new_uid);
		ksu_install_fd();
		return 0;
	}

	if (likely(is_appuid(new_uid) && ksu_uid_should_umount(new_uid))) {
		susfs_set_current_proc_no_su();
		susfs_set_current_proc_umounted();
		susfs_set_current_proc_umounted_for_zygote_next();
		goto do_susfs_work;
	}

	if (ksu_is_allow_uid_for_current(new_uid)) {
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
		if (current->seccomp.mode == SECCOMP_MODE_FILTER && current->seccomp.filter) {
			ksu_seccomp_allow_cache(current->seccomp.filter, __NR_reboot);
		}
#else
		disable_seccomp();
#endif

#ifdef KSU_KPROBES_HOOK
		ksu_set_task_tracepoint_flag(current);
#endif
		return 0;
	}

	susfs_set_current_proc_no_su();
	return 0;

do_susfs_work:
	/* Do not umount here as we are in init namespace now */
	ksu_handle_extra_susfs_work();
	return 0;
}
#endif

int ksu_handle_setresuid(uid_t old_uid, uid_t new_uid)
{
    // we rely on the fact that zygote always call setresuid(3) with same uids

#ifdef CONFIG_KSU_SUSFS
    if (susfs_is_current_zygote_next_domain())
        return handle_zygote_next_setresuid(new_uid);

    if (!is_zygote(current_cred()))
        return 0;

    if (is_isolated_process(new_uid)) {
        susfs_set_current_proc_no_su();
        goto do_umount;
    }
#endif

    pr_info("handle_setresuid from %d to %d\n", old_uid, new_uid);

    if (unlikely(is_uid_manager(new_uid))) {

#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
        if (current->seccomp.mode == SECCOMP_MODE_FILTER && current->seccomp.filter) {
            ksu_seccomp_allow_cache(current->seccomp.filter, __NR_reboot);
        }
#else
		disable_seccomp();
#endif

#ifdef KSU_KPROBES_HOOK
        ksu_set_task_tracepoint_flag(current);
#endif

        pr_info("install fd for manager: %d\n", new_uid);
        ksu_install_fd();
        return 0;
    }

#ifdef CONFIG_KSU_SUSFS
    if (likely(is_appuid(new_uid) && ksu_uid_should_umount(new_uid))) {
        susfs_set_current_proc_no_su();
        goto do_umount;
    }
#endif

    if (ksu_is_allow_uid_for_current(new_uid)) {
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0)
        if (current->seccomp.mode == SECCOMP_MODE_FILTER && current->seccomp.filter) {
            ksu_seccomp_allow_cache(current->seccomp.filter, __NR_reboot);
        }
#else
		disable_seccomp();
#endif

#ifdef KSU_KPROBES_HOOK
		ksu_set_task_tracepoint_flag(current);
#endif
	} else {
#ifdef CONFIG_KSU_SUSFS
		susfs_set_current_proc_no_su();
#endif
#ifdef KSU_KPROBES_HOOK
		ksu_clear_task_tracepoint_flag_if_needed(current);
#endif
    }

#ifndef CONFIG_KSU_SUSFS
    // Handle kernel umount
    ksu_handle_umount(old_uid, new_uid);
#else
    return 0;

do_umount:
    ksu_handle_umount(old_uid, new_uid);
    ksu_handle_extra_susfs_work();
    susfs_set_current_proc_umounted();
#endif

    return 0;
}

void __init ksu_setuid_hook_init(void)
{
	ksu_kernel_umount_init();
}

void __exit ksu_setuid_hook_exit(void)
{
	pr_info("ksu_core_exit\n");
	ksu_kernel_umount_exit();
}
