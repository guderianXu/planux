/*
 * Exercise the actual notifier, dev_pm_ops and suspend_count in nv.c.
 * Use a synthetic PCI function. No device, kernel or GPU calls cross the
 * test boundary. Link-time section GC drops the rest of the driver.
 */
#include "nvidia/nv.c"

extern int printf(const char *format, ...);

static struct pci_dev gpu;
static nv_linux_state_t adapter;
static int saves, resumes, stops, starts, unsafe, refs, locks, modeset, uvm, fail_save;
nv_pm_action_depth_t nv_procfs_pm_action_depth = NV_PM_ACTION_DEPTH_DEFAULT;
const struct bus_type pci_bus_type = { .name = "pci" };

void down(struct semaphore *sem) { locks++; }
void up(struct semaphore *sem) { locks--; }
void down_write(struct rw_semaphore *sem) { locks++; }
void up_write(struct rw_semaphore *sem) { locks--; }
int pci_save_state(struct pci_dev *pdev) { return 0; }
void os_pci_trigger_flr(void *handle) { unsafe++; }
void pm_runtime_allow(struct device *dev) { unsafe++; }
void pm_runtime_forbid(struct device *dev) { unsafe++; }
void dev_pm_domain_set(struct device *dev, struct dev_pm_domain *pd) { unsafe++; }
int nv_printf(NvU32 level, const char *fmt, ...) { return 0; }
NvBool rm_is_altstack_in_use(void) { return NV_FALSE; }
void nvidia_modeset_suspend(NvU32 id) { modeset++; }
void nvidia_modeset_resume(NvU32 id) { if (--modeset < 0) unsafe++; }
NV_STATUS nv_uvm_suspend(void) { uvm++; return NV_OK; }
NV_STATUS nv_uvm_resume(void) { uvm--; return NV_OK; }
void nv_set_safe_to_mmap_locked(nv_state_t *nv, NvBool safe) {}
void nv_revoke_gpu_mappings_locked(nv_state_t *nv) {}
void nv_kthread_q_flush(nv_kthread_q_t *q) {}
void nv_kthread_q_stop(nv_kthread_q_t *q) {}
int nv_kthread_q_init(nv_kthread_q_t *q, const char *name) { return 0; }
void nv_kthread_q_item_init(nv_kthread_q_item_t *item, nv_q_func_t fn, void *arg) {}

NV_STATUS rm_transition_dynamic_power(nvidia_stack_t *sp, nv_state_t *nv,
                                      NvBool enter, NvBool *again)
{
    return NV_ERR_NOT_SUPPORTED;
}

NV_STATUS rm_power_management(nvidia_stack_t *sp, nv_state_t *nv, nv_pm_action_t action)
{
    if (action == NV_PM_ACTION_RESUME)
        resumes++;
    else {
        saves++;
        if (fail_save && !--fail_save) {
            return NV_ERR_GENERIC;
        }
    }
    return NV_OK;
}

NV_STATUS rm_ref_dynamic_power(nvidia_stack_t *sp, nv_state_t *nv, nv_dynamic_power_mode_t mode)
{
    refs++;
    return NV_OK;
}

void rm_unref_dynamic_power(nvidia_stack_t *sp, nv_state_t *nv, nv_dynamic_power_mode_t mode)
{
    refs--;
}

NV_STATUS rm_stop_user_channels(nvidia_stack_t *sp, nv_state_t *nv)
{
    stops++;
    return NV_OK;
}

NV_STATUS rm_restart_user_channels(nvidia_stack_t *sp, nv_state_t *nv)
{
    starts++;
    if ((nv->flags & NV_FLAG_SUSPENDED) || saves != resumes || uvm)
        unsafe++;
    return NV_OK;
}

enum sleep_path { STANDBY, CANCEL, HYBRID, ROLLBACK, RESTORE, NESTED, FAIL };

static int cycle(enum sleep_path path, int notifier)
{
    nv_state_t *nv = NV_STATE_PTR(&adapter);
    struct device *dev = adapter.dev;
    unsigned long before = path == STANDBY ? PM_SUSPEND_PREPARE : PM_HIBERNATION_PREPARE;
    unsigned long after = path == STANDBY ? PM_POST_SUSPEND : PM_POST_HIBERNATION;
    int expected = !notifier && (path == HYBRID || path == ROLLBACK) ? 2 : 1;
    int bad = 0;

    nv->preserve_vidmem_allocations = notifier;
    fail_save = path == FAIL;
    saves = resumes = stops = starts = unsafe = 0;
    if (notifier) {
        int result = nv_pm_notifier(NULL, before, NULL);
        if (path == FAIL) {
            bad |= result != NOTIFY_BAD;
            goto done;
        }
        bad |= result != NOTIFY_OK;
    }
    if (path == FAIL) {
        bad |= nv_pm_ops.freeze(dev) != -EIO;
        goto done;
    }
    if (path != STANDBY) {
        bad |= nv_pm_ops.freeze(dev) != 0;
        bad |= adapter.suspend_count != notifier;
        if (path == RESTORE) {
            /* Restored memory contains the freeze reference, not the later thaw. */
            bad |= nv_pm_ops.restore(dev) != 0;
        } else {
            if (path == NESTED) {
                bad |= nv_pm_ops.freeze(dev) != 0;
                bad |= adapter.suspend_count != notifier + 1;
                bad |= nv_pm_ops.thaw(dev) != 0;
                bad |= adapter.suspend_count != notifier;
            }
            bad |= nv_pm_ops.thaw(dev) != 0;
            bad |= adapter.suspend_count != 0;
            bad |= !!(nv->flags & NV_FLAG_SUSPENDED) != notifier;
        }
    }
    if (path == HYBRID || path == STANDBY) {
        bad |= nv_pm_ops.suspend(dev) != 0;
        bad |= adapter.suspend_count != notifier;
        bad |= nv_pm_ops.resume(dev) != 0;
    } else if (path == ROLLBACK) {
        bad |= nv_pm_ops.poweroff(dev) != 0;
        bad |= adapter.suspend_count != notifier;
        bad |= nv_pm_ops.restore(dev) != 0;
    }
    if (notifier) {
        bad |= adapter.suspend_count || !(nv->flags & NV_FLAG_SUSPENDED) || resumes || starts;
        bad |= nv_pm_notifier(NULL, after, NULL) != NOTIFY_OK;
    }
done:
    return bad || fail_save || unsafe || refs || locks || modeset || uvm ||
           adapter.suspend_count || (nv->flags & NV_FLAG_SUSPENDED) ||
           nv_system_power_state != NV_POWER_STATE_RUNNING ||
           saves != expected || resumes != expected || stops != notifier || starts != notifier;
}

static void init_adapter(struct pci_dev *pdev, nv_linux_state_t *nvl, NvU32 id)
{
    nv_state_t *nv = NV_STATE_PTR(nvl);
    pdev->dev.bus = &pci_bus_type;
    nvl->dev = &pdev->dev;
    pci_set_drvdata(pdev, nvl);
    nv->gpu_id = id;
    nv->flags = NV_FLAG_INITIALIZED;
}

static int test_partial_suspend(void)
{
    static struct pci_dev other_gpu;
    static nv_linux_state_t other;
    nv_state_t *first = NV_STATE_PTR(&adapter), *second = NV_STATE_PTR(&other);
    int bad = 0;

    init_adapter(&other_gpu, &other, 8);
    adapter.next = &other;
    first->preserve_vidmem_allocations = second->preserve_vidmem_allocations = 1;
    /* An inactive second device must not add a channel or modeset reference. */
    second->flags = 0;
    bad |= cycle(HYBRID, 1);
    bad |= other.suspend_count || (second->flags & NV_FLAG_SUSPENDED);
    second->flags = NV_FLAG_INITIALIZED;

    /* Roll back the first GPU even if the second fails. Do not restart
     * either set of channels until both GPUs and UVM have resumed. */
    for (int device = 1; device <= 2; device++) {
        saves = resumes = stops = starts = unsafe = 0;
        fail_save = device;
        bad |= nv_pm_notifier(NULL, PM_HIBERNATION_PREPARE, NULL) != NOTIFY_BAD;
        bad |= fail_save || unsafe || refs || locks || modeset || uvm;
        bad |= adapter.suspend_count || other.suspend_count;
        bad |= !!((first->flags | second->flags) & NV_FLAG_SUSPENDED);
        bad |= saves != device || resumes != device || stops != 2 || starts != 2;
        bad |= nv_system_power_state != NV_POWER_STATE_RUNNING;
    }
    adapter.next = NULL;
    return bad;
}

int main(void);
int main(void)
{
    static const char *const names[] = {
        "standby", "canceled snapshot", "hybrid RAM wake", "platform rollback",
        "disk restore", "nested freeze", "failed save"
    };
    nv_state_t *nv = NV_STATE_PTR(&adapter);
    int failures = 0;

    init_adapter(&gpu, &adapter, 7);
    nv_linux_devices = &adapter;
    for (int notifier = 1; notifier >= 0; notifier--) {
        for (int path = STANDBY; path <= FAIL; path++) {
            nv_system_power_state = NV_POWER_STATE_RUNNING;
            adapter.suspend_count = refs = locks = modeset = uvm = 0;
            nv->flags = NV_FLAG_INITIALIZED;
            /* Do not reset the driver between iterations of a scenario. */
            for (int i = 0; i < 256; i++) {
                if (!cycle(path, notifier))
                    continue;
                printf("FAIL %s notifier=%d cycle=%d depth=%u suspended=%d save/resume=%d/%d "
                       "channels=%d/%d unsafe=%d modeset=%d refs=%d locks=%d\n",
                       names[path], notifier, i, adapter.suspend_count, !!(nv->flags & NV_FLAG_SUSPENDED),
                       saves, resumes, stops, starts, unsafe, modeset, refs, locks);
                failures++;
                break;
            }
        }
    }
    if (test_partial_suspend()) {
        printf("FAIL inactive adapter or partial multi-GPU rollback\n");
        failures++;
    }
    if (!failures)
        printf("NVIDIA PM: 7 paths x 2 notifier modes x 256 cycles and multi-GPU rollback passed\n");
    return !!failures;
}
