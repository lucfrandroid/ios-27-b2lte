/*
 * What the BSD half needs of the VM that its headers do not give it: for ramfs (bsd/miscfs/ramfs), whose file
 * contents are pageable kernel memory, the compressor's to take when they lie cold.
 *
 *   hakios_vm_privileged()        the current thread is one the VM lets take its reserve (the pageout daemon and
 *                                 its kin): one that must not wait for a lock held by a thread that may itself be
 *                                 waiting for memory
 *   hakios_jit_line_hold()        the kernel's own address of a line of the current task's JIT code (a64emu.c)
 *   hakios_kernel_text()          memory of the kernel's made its code (iokit/Kernel/LifsKext.cpp)
 */
#include <kern/thread.h>
#include <kern/task.h>
#include <vm/vm_kern_xnu.h>
#include <vm/vm_map_internal.h>
#include <vm/vm_map_lock_internal.h>
#include <vm/vm_object_internal.h>
#include <vm/vm_page_internal.h>
#include <vm/pmap.h>
#include <arm/caches_internal.h>
#include <arm/pmap/pmap_internal.h>
#include <arm64/tlb.h>

bool hakios_vm_privileged(void);

bool
hakios_vm_privileged(void)
{
	return (current_thread()->options & TH_OPT_VMPRIV) != 0;
}


/* the shared cache's slide in the current task, for a report that names code by it (errtrace in the BSD side, which
 * does not see the task's insides) */
uint32_t
hakios_task_slide(void)
{
	return current_task()->task_shared_region_slide;
}

uint32_t *hakios_jit_line_hold(user_addr_t line, void **held);
void hakios_jit_line_release(void *held);

/*
 * The kernel's address of a line (64 bytes) of the current task's memory, if that is anonymous memory mapped with MAP_JIT,
 * and in memory now; NULL if not. WebKit maps its JIT memory twice where the processor cannot switch a thread's rights
 * (JavaScriptCore's initializeSeparatedWXHeaps): the code's address is not writable, only a secret second one is. The
 * object stays locked until hakios_jit_line_release(), so the page can neither go to the compressor nor be freed.
 */
uint32_t *
hakios_jit_line_hold(user_addr_t line, void **held)
{
	VM_MAP_FIND_LOCK_CTX_DECLARE(ctx);
	vm_map_t map = current_map();
	vm_map_offset_t at = vm_map_trunc_page(line, VM_MAP_PAGE_MASK(map));
	vm_object_t object = VM_OBJECT_NULL;
	vm_page_t page = VM_PAGE_NULL;
	vm_map_entry_t entry;
	vm_object_offset_t offset;

	if (vm_map_find_entry_sh_locked(ctx, &map, at, VMRL_FIND_SH_DEFAULT) != KERN_SUCCESS) {
		return NULL;
	}
	entry = vm_map_found_entry_get_entry(ctx);
	if (!entry->is_sub_map && entry->used_for_jit && !entry->needs_copy) {
		object = VME_OBJECT(entry);
	}
	if (object != VM_OBJECT_NULL) {
		offset = vm_map_lock_ctx_offset_for_address(ctx, at) + (line - at);
		vm_object_lock(object);
		if (object->internal && object->vo_copy == VM_OBJECT_NULL) {
			page = vm_page_lookup(object, vm_object_trunc_page(offset));
		}
		if (page != VM_PAGE_NULL && (page->vmp_busy || page->vmp_absent || VMP_ERROR_GET(page) || page->vmp_cleaning ||
		    vm_page_is_fictitious(page) || !pmap_valid_page(VM_PAGE_GET_PHYS_PAGE(page)))) {
			page = VM_PAGE_NULL;
		}
		if (page == VM_PAGE_NULL) {
			vm_object_unlock(object);
		}
	}
	vm_map_found_entry_sh_unlock(ctx, &map);
	if (page == VM_PAGE_NULL) {
		return NULL;
	}
	SET_PAGE_DIRTY(page, FALSE);
	*held = object;
	return (uint32_t *)(phystokv(ptoa(VM_PAGE_GET_PHYS_PAGE(page))) + (offset & PAGE_MASK));
}

void
hakios_jit_line_release(void *held)
{
	vm_object_unlock((vm_object_t)held);
}

int hakios_kernel_text(vm_offset_t va, vm_size_t size);

/*
 * [va, va + size), whole pages of kernel_map that hold code now, made read only and the kernel's to run; never a program's. 0, or -1
 * and nothing changed. pmap_enter() refuses such a mapping and pmap_protect() never clears PNX, and every table over the kernel's
 * dynamic memory forbids it for all below it (ARM_DYNAMIC_TABLE_XN), so that goes too: each other page keeps its own PNX.
 * After redwood_pmap_kernel_text() in Jesvi-iOS' xnu/redwood.patch, APSL 2.0.
 */
int
hakios_kernel_text(vm_offset_t va, vm_size_t size)
{
	const pt_attr_t *const attr = pmap_get_pt_attr(kernel_pmap);
	const vm_offset_t end = va + size;

	for (vm_offset_t at = va; at < end; at += PAGE_SIZE) {
		pt_entry_t *pte = pmap_pte(kernel_pmap, at);

		if (pte == NULL || (*pte & ARM_PTE_TYPE_MASK) != ARM_PTE_TYPE_VALID || (*pte & ARM_PTE_HINT_MASK) != 0) {
			return -1;
		}
	}
	CleanPoU_DcacheRegion(va, size);
	for (vm_offset_t at = va; at < end; at += PAGE_SIZE) {
		pt_entry_t *pte = pmap_pte(kernel_pmap, at);

		/* (write_pte() writes all the entries of a page of ours: four, on tables of 4 KB) */
		write_pte(pte, (*pte & ~(ARM_PTE_APMASK | ARM_PTE_PNX)) | ARM_PTE_AP(AP_RONA) | ARM_PTE_NX);
		for (unsigned level = pt_attr_root_level(attr); level < pt_attr_leaf_level(attr); level++) {
			tt_entry_t *tte = pmap_ttne(kernel_pmap, level, at);

			if (tte != NULL && tte_is_table(*tte)) {
				os_atomic_andnot(tte, ARM_TTE_TABLE_PXN, relaxed);
			}
		}
	}
	__builtin_arm_dsb(DSB_ISH);
	flush_mmu_tlb();                /* all of it: the tables' entries are kept apart from the pages' */
	InvalidatePoU_IcacheRegion(va, size);
	return 0;
}
