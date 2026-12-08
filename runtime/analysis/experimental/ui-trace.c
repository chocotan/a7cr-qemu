/* Trace original UI messages without calling UI functions on another thread. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>
#include "hdmi-config.h"
#include "hdmi-format-service.h"
#include "display-service.h"
#include "release-inhibit.h"
#include "timecode-service.h"
#include "gui-model-store.h"
#include "headless-osd.h"

static int fd = -1;
static __thread unsigned receives, upm_logs;
static unsigned events, remote_sends, sync_logs;
static uintptr_t app_base;
static int (*receive_next)(unsigned, void **, long);
static int (*send_next)(unsigned, void *);
static int (*sync_next)(unsigned, void *);
static unsigned (*size_next)(void *);
static unsigned (*source_next)(void *);
static int (*allocate_next)(unsigned, void **, unsigned, unsigned);
static int (*free_next)(unsigned, void *);
static int (*set_source_next)(void *, unsigned);
static unsigned hdmi_observer;
extern int a7cr_hdmi_register(unsigned *, const void *, unsigned, void *);
extern int a7cr_updater_close(int, const void *, unsigned, void *);
extern int a7cr_capid_send(unsigned, void *);
extern int a7cr_dmm_send(void *);
extern int sa_address_reply(const unsigned char *, unsigned char *);
extern int a7cr_pin_dispatch(unsigned, void *);
extern int a7cr_pin_handles(unsigned);
extern int a7cr_audio_dispatch(unsigned, void *, int *);
extern void a7cr_resource_lz_arm(void);
extern int a7cr_pin_release(unsigned, void *, int (*)(unsigned, void *), int *);
static unsigned updater_touched;
static struct a7cr_hdmi_config hdmi_config;
/* Reported panel/EVF geometry; the 640x480 surface this board renders matches it. */
static struct display_info virtual_display = {640, 480, 640, 480, 1, 1};
static struct a7cr_display_state display_state;
static struct a7cr_release_state release_state;
static struct a7cr_timecode_state timecode_state;
static pthread_mutex_t hdmi_mutex = PTHREAD_MUTEX_INITIALIZER;
static void (*create_next)(void *, void *, void *, void *, void *, void *, void *, void *);
static void *create_original;
static pthread_mutex_t screen_mutex = PTHREAD_MUTEX_INITIALIZER;

static void record(const char *tag, unsigned id, void *message, long result, void *caller)
{
    char text[1800], comm[32] = {0};
    Dl_info info = {0};
    unsigned size = message && size_next ? size_next(message) : 0;
    unsigned source = message && source_next ? source_next(message) : 0;
    unsigned words[8] = {0};
    int f = open("/proc/thread-self/comm", O_RDONLY);
    if (f >= 0) {
        ssize_t n = read(f, comm, sizeof comm - 1);
        close(f);
        if (n > 0 && comm[n - 1] == '\n') comm[n - 1] = 0;
    }
    if (message && size) memcpy(words, message, size < sizeof words ? size : sizeof words);
    dladdr(caller, &info);
    int n = snprintf(text, sizeof text,
        "UI_TRACE %s tid=%ld comm=%s id=%#x size=%u src=%#x rc=%ld caller=%s+%#lx words=%08x,%08x,%08x,%08x,%08x,%08x,%08x,%08x\n",
        tag, syscall(SYS_gettid), comm, id, size, source, result,
        info.dli_fname ? info.dli_fname : "?",
        info.dli_fbase ? (unsigned long)caller - (unsigned long)info.dli_fbase : (unsigned long)caller,
        words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7]);
    if (fd < 0) fd = open("/dev/console", O_WRONLY);
    if (n > 0 && n < (int)sizeof text && fd >= 0) (void)!write(fd, text, n);
}

static void setup(void)
{
    if (!receive_next) receive_next = dlsym(RTLD_NEXT, "osal_rcv_msg_tmo");
    if (!send_next) send_next = dlsym(RTLD_NEXT, "osal_snd_msg");
    if (!sync_next) sync_next = dlsym(RTLD_NEXT, "osal_snd_sync_msg");
    if (!size_next) size_next = dlsym(RTLD_NEXT, "osal_msg_size");
    if (!source_next) source_next = dlsym(RTLD_NEXT, "osal_get_msg_src");
    if (!allocate_next) allocate_next = dlsym(RTLD_NEXT, "osal_valloc_msg_wait");
    if (!free_next) free_next = dlsym(RTLD_NEXT, "osal_free_msg");
    if (!set_source_next) set_source_next = dlsym(RTLD_NEXT, "osal_set_msg_src");
}

static pthread_once_t gui_once = PTHREAD_ONCE_INIT;
static unsigned gui_stop;
static void gui_log(const char *tag, const char *detail)
{
    char line[1100];
    int n = snprintf(line, sizeof line, "%s %s\n", tag, detail);
    if (fd < 0) fd = open("/dev/console", O_WRONLY);
    if (fd >= 0 && n > 0 && n < (int)sizeof line) (void)!write(fd, line, n);
}
static void gui_start(void)
{
    int (*stat_queue)(unsigned, unsigned *) = dlsym(RTLD_NEXT, "osal_stat_msgq");
    unsigned state[4] = {0};
    if (!stat_queue || stat_queue(GUI_MODEL_QUEUE, state) || state[1] || state[2] || state[3]) {
        gui_log("GUI_MODEL_FAILED", "queue ownership unknown; caller retains packet");
        return;
    }
    int claim = open("/log/qemu/gui-model.claim", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (claim < 0 || close(claim)) {
        gui_log("GUI_MODEL_FAILED", "exclusive per-boot claim unavailable");
        return;
    }
    struct gui_model_store_ops ops = {NULL, size_next, free_next, hosd_persist, gui_log, &gui_stop};
    if (gui_model_service_start(&ops)) gui_log("GUI_MODEL_FAILED", "state endpoint initialization failed");
}

static void inject_menu_now(void);
static int menu_after_screen;
/* Cache the flag at load time: the app can clear or rewrite environ before the
   first create_screen, and arm() may run after that screen was built. */
__attribute__((constructor)) static void cache_flags(void)
{
    const char *flag = getenv("A7CR_MENU_AFTER_SCREEN");
    menu_after_screen = flag && flag[0] == '1';
}
static void observe_create(void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h)
{
    /* The dispatch slot can be re-read/copied by the app; if our own wrapper ended up
       in create_next the trampoline would recurse forever (measured 87182 entries in
       ui-trace-20261208-235602). Refuse to re-enter and name the fault. */
    void (*fn)(void *, void *, void *, void *, void *, void *, void *, void *) = create_next;
    if ((void *)fn == (void *)observe_create) {
        static unsigned guard_once;
        if (!guard_once++) record("CREATE_RECURSION_GUARD", (unsigned)(uintptr_t)b, NULL, 0,
                                  __builtin_return_address(0));
        fn = (void *)create_original;
    }
    if (!fn) return;
    record("CREATE_SCREEN_ENTER", (unsigned)(uintptr_t)b, NULL, (long)(uintptr_t)c, __builtin_return_address(0));
    fn(a, b, c, d, e, f, g, h);
    record("CREATE_SCREEN_RETURN", (unsigned)(uintptr_t)b, NULL, 0, __builtin_return_address(0));
    record("CREATE_WRAPPER_TAIL", (unsigned)(uintptr_t)b, NULL, menu_after_screen,
           __builtin_return_address(0));
    if (menu_after_screen && (unsigned)(uintptr_t)b == 0x308u)
        inject_menu_now();
}

/* AppFw's native input callback copies an InfraInputEvent to SID 0x5503e0.
 * Dynamic 0x7ae0xx callback mailboxes interpret source==destination as shutdown. */
static void inject_menu_now(void)
{
    static int done;
    record("KEY_INJECT_ENTER", 0, NULL, done, __builtin_return_address(0));
    if (done) return;
    if (!allocate_next || !send_next || !set_source_next || !free_next) {
        record("KEY_INJECT_PENDING", 0, NULL, (long)(uintptr_t)allocate_next, __builtin_return_address(0));
        return;
    }
    done = 1;
    const unsigned queue = 0x5503e0u;
    for (int status = 1; status >= 0; status--) {
        void *msg = NULL;
        if (allocate_next(queue, &msg, 32, 1) || !msg) {
            record("KEY_INJECT_ALLOC_FAIL", queue, NULL, -1, __builtin_return_address(0));
            return;
        }
        unsigned *w = msg;
        for (int i = 0; i < 8; i++) w[i] = 0;
        w[0] = 0x1ab; w[2] = (unsigned)status; w[3] = (unsigned)!status; w[6] = 1;
        set_source_next(msg, queue);
        record("KEY_INJECT_APP_REQUEST", queue, msg, 0, __builtin_return_address(0));
        int rc = send_next(queue, msg);
        record("KEY_INJECT_APP_RESULT", queue, NULL, rc, __builtin_return_address(0));
        if (rc) free_next(queue, msg);
    }
}

static void arm(void)
{
    Dl_info info = {0};
    void *symbol = dlsym(RTLD_DEFAULT, "Application_System_Init");
    if (!symbol || !dladdr(symbol, &info) || !info.dli_fbase) return;
    uintptr_t base = (uintptr_t)info.dli_fbase;
    if (__atomic_load_n(&app_base, __ATOMIC_ACQUIRE) == base) return;
    pthread_mutex_lock(&screen_mutex);
    if (app_base == base) { pthread_mutex_unlock(&screen_mutex); return; }
    uintptr_t *slot = (uintptr_t *)(base + 0x58dbf38UL);
    if ((uintptr_t)symbol != base + 0x17969f8UL || *slot != base + 0x17cdbe0UL) {
        record("SLOT_MISMATCH", 0, NULL, *slot - base, symbol);
        pthread_mutex_unlock(&screen_mutex);
        return;
    }
    if (mprotect((void *)((uintptr_t)slot & ~4095UL), 4096, PROT_READ | PROT_WRITE)) {
        record("SLOT_MPROTECT_FAIL", 0, NULL, -1, symbol);
        pthread_mutex_unlock(&screen_mutex);
        return;
    }
    create_next = (void *)*slot;
    create_original = (void *)*slot;
    *slot = (uintptr_t)observe_create;
    __atomic_store_n(&app_base, base, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&screen_mutex);
    record("SCREEN_ARMED", 0, NULL, *slot, symbol);
    {
        static int env_logged;
        if (!env_logged++) {
            const char *flag = getenv("A7CR_MENU_AFTER_SCREEN");
            menu_after_screen = flag && flag[0] == '1';
            record("ENV_MENU_FLAG", flag ? 1u : 0u, NULL, flag ? (long)strlen(flag) : -1,
                   __builtin_return_address(0));
        }
    }
    char text[400];
    int n = snprintf(text, sizeof text, "UI_TRACE CONFIG base=%#lx config=%.255s\n", (unsigned long)base, (char *)(base + 0x370cdb0UL));
    if (n > 0 && n < (int)sizeof text && fd >= 0) (void)!write(fd, text, n);
}

int osal_rcv_msg_tmo(unsigned id, void **message, long timeout)
{
    setup();
    void *caller = __builtin_return_address(0);
    Dl_info info = {0};
    int app_caller = dladdr(caller, &info) && info.dli_fname && strstr(info.dli_fname, "appFw.so");
    if (app_caller) {
        if (getenv("A7CR_DISPLAY_MODEL")) a7cr_resource_lz_arm();
        arm();
    }
    /* A7C2's solution for the boot-sequence stall: the application allocates the
       0x81cf61xx sequence queues for cold-boot step 42 and QEMU delivers nothing on
       them. Deliver one known-good 48-byte sequence event (frame 0x2003, code 0x8201)
       per queue, once, from the BB dispatcher source. */
    if (getenv("A7CR_SEQ_EVENT") && app_caller && (id >> 16) == 0x81cfu && id != 0x92840747u &&
        allocate_next && send_next && set_source_next) {
        static unsigned delivered[16], delivered_times[16];
        static unsigned delivered_count;
        int slot = -1;
        for (unsigned i = 0; i < delivered_count && i < 16; i++)
            if (delivered[i] == id) { slot = (int)i; break; }
        if (slot < 0 && delivered_count < 16) {
            slot = (int)delivered_count;
            delivered[delivered_count++] = id;
            /* The boot dispatcher consumes one fulfilment per step; A7C2 delivers its
               single event late instead. Allow a bounded number per queue so the next
               step is not starved, and log each. */
            void *msg = NULL;
            if (slot >= 0 && delivered_times[slot] < 1 &&
                !allocate_next(id, &msg, 48, 1) && msg) {
                delivered_times[slot]++;
                unsigned char *b = msg;
                for (int i = 0; i < 48; i++) b[i] = 0;
                b[0] = 0x03; b[1] = 0x20;
                b[2] = 0x01; b[3] = 0x82;
                b[4] = 48;
                b[10] = 3;
                set_source_next(msg, 0x92840747u);
                int sent = send_next(id, msg);
                record("SEQ_EVENT", id, msg, sent, caller);
                if (sent) free_next(id, msg);
            }
        }
    }
    /* A7C2's BB output-ready fulfilment: when the app blocks on the BB dispatcher
       queue, hand it the single 0x2003/0x8201 event it waits for. Delivered here
       (on the actual wait) instead of at an arbitrary earlier moment. */
    if (getenv("A7CR_BB_READY") && app_caller && id == 0x92840747u &&
        allocate_next && send_next && set_source_next) {
        static int bb_ready_sent[4];
        static unsigned bb_ready_index;
        unsigned slot = bb_ready_index < 4 ? bb_ready_index : 3;
        if (bb_ready_sent[slot] < 2) {
            void *msg = NULL;
            if (!allocate_next(id, &msg, 48, 1) && msg) {
                unsigned char *b = msg;
                for (int i = 0; i < 48; i++) b[i] = 0;
                b[0] = 0x03; b[1] = 0x20;
                b[2] = 0x01; b[3] = 0x82;
                b[4] = 48;
                b[10] = 3;
                set_source_next(msg, 0x92840747u);
                int sent = send_next(id, msg);
                record("BB_READY_EVENT", id, msg, sent, caller);
                if (sent) free_next(id, msg);
                else if (bb_ready_index < 4) bb_ready_index++;
                bb_ready_sent[slot]++;
            }
        }
    }
    unsigned n = receives++;
    int frame_queue=id==0x8288076cu || id==0x80820884u || id==0x8082088bu;
    if (!n || ((id == 0x5503e0u || app_caller || frame_queue) && n < 100)) record("RECV_WAIT", id, NULL, timeout, caller);
    int rc = receive_next ? receive_next(id, message, timeout) : -38;
    if (!rc && (!n || ((id == 0x5503e0u || app_caller || frame_queue) && n < 100))) record("RECV_GOT", id, message ? *message : NULL, rc, caller);
    /* A timeout on an appFw wait is what the BB wrapper turns into its model-system
       assert; log the queue so the missing reply is named, not guessed. */
    if (!rc && id == 0x5503e0u && message && *message && size_next &&
        size_next(*message) == 32 && source_next(*message) == 0x5503e0u &&
        ((const unsigned *)(*message))[0] != 0x66u)
        record("INPUT_RECEIVED", id, *message, rc, caller);
    if (rc && app_caller) record("RECV_TIMEOUT", id, NULL, rc, caller);
    return rc;
}

/* Capture the original assert chain: libc's __assert_fail is reached only after the
   firmware printed its own "assert at <file>:<line>" line, and the frame-pointer
   chain still contains the failing caller. Log module+offset per frame so the
   exact call path is evidence instead of a guess, then keep the abort. */
__attribute__((noreturn)) void __assert_fail(const char *assertion, const char *file,
                                             unsigned line, const char *function)
{
    char text[300];
    int n = snprintf(text, sizeof text, "ASSERT_CHAIN file=%s line=%u fn=%.120s\n",
                     file ? file : "?", line, function ? function : "?");
    if (n > 0 && fd >= 0) (void)!write(fd, text, n);
    unsigned long *frame = (unsigned long *)__builtin_frame_address(0);
    for (int depth = 0; depth < 24 && frame; depth++) {
        unsigned long saved_fp = frame[0], lr = frame[1];
        Dl_info info = {0};
        if (lr && dladdr((void *)lr, &info) && info.dli_fbase) {
            int m = snprintf(text, sizeof text, "ASSERT_FRAME %d %s+%#lx\n", depth,
                             info.dli_fname ? info.dli_fname : "?",
                             (unsigned long)lr - (unsigned long)info.dli_fbase);
            if (m > 0 && fd >= 0) (void)!write(fd, text, m);
        }
        if (saved_fp <= (unsigned long)frame) break;
        frame = (unsigned long *)saved_fp;
    }
    abort();
}

static int osal_snd_msg_impl(unsigned id, void *message)
{
    setup();
    if (id == GUI_MODEL_QUEUE && getenv("A7CR_DISPLAY_MODEL")) {
        pthread_once(&gui_once, gui_start);
        int rc;
        if (gui_model_service_send(id, message, &rc)) return rc;
        return -1021;
    }
    if (id == 0x92840747u && message && size_next && size_next(message) >= 4 &&
        ((const unsigned short *)message)[1] == 0x327u) {
        static int once;
        if (!once++) record("CMDX327_ENTER", id, message,
                            (allocate_next?1:0)|(source_next?2:0)|(send_next?4:0)|(free_next?8:0),
                            __builtin_return_address(0));
    }
    {
        /* Temporary cold-boot visibility: every app-originated send, bounded. */
        static unsigned all_sends;
        Dl_info info = {0};
        void *caller = __builtin_return_address(0);
        if (dladdr(caller, &info) && info.dli_fname && strstr(info.dli_fname, "appFw.so") &&
            __atomic_fetch_add(&all_sends, 1, __ATOMIC_RELAXED) < 200)
            record("SEND_ALL", id, message, 0, caller);
    }
    if (id==0x8288076cu || id==0x80820884u || id==0x8082088bu)
        record("FRAME_LOCAL_SEND",id,message,0,__builtin_return_address(0));
    int audio_rc;
    if (getenv("A7CR_DISPLAY_MODEL") && a7cr_audio_dispatch(id,message,&audio_rc)) {
        record("AUDIO_DISPATCH", id, NULL, audio_rc, __builtin_return_address(0));
        return audio_rc;
    }
    /* A7C2 solution for the same wrapper: the 0x92840747 endpoint must be served,
        not refused (a refused send is fatal, appFw's send_and_wait_cmp_i asserts at
        infra_wrapper_bb_ipsx_sp_pp_branch.cpp:906). Serve the two cold-boot commands
        we can validate, consume the "ignore response" notice without a reply. */
    if (id == 0x92840747u && message && size_next && size_next(message) >= 4 &&
        source_next && allocate_next && set_source_next && send_next && free_next) {
        const unsigned short *head = message;
        {
            static unsigned seen[8];
            unsigned cmd = head[1] & 0xff;
            if ((cmd & 7) == (cmd & 7) && seen[cmd & 7] < 1) {
                seen[cmd & 7]++;
                record("BB_ENTER", id, message, size_next(message), __builtin_return_address(0));
            }
        }
        unsigned size = size_next(message);
        unsigned source = source_next(message);
        if (head[0] == 0x200du && head[1] == 0x14eu) {
            record("BB_IGNORE_CONSUMED", id, message, size, __builtin_return_address(0));
            free_next(id, message);
            return 0;
        }
        /* Display-service commands (0x141/0x159/0x15f/0x160/0x11b/0x144/0x14f/0x164/
           0x169/0x2500-0x109 ...) accept fire-and-forget requests: A7M4's verified
           model stores the value and returns reply_size 0. A7CR sends 0x200d/0x159
           here, and refusing that send asserts at bb_ipsx:949. */
        if (head[0] == 0x200du && source && (source >> 28) == 8) {
            unsigned char wire[24];
            unsigned reply_size = 0;
            struct a7cr_display_state staged = display_state;
            int rc;
            pthread_mutex_lock(&hdmi_mutex);
            rc = a7cr_display_reply(&staged, message, size, wire, &reply_size);
            pthread_mutex_unlock(&hdmi_mutex);
            if (!rc) {
                if (!reply_size) {
                    display_state = staged;
                    record("DISPLAY_CONSUMED", id, message, 0, __builtin_return_address(0));
                    free_next(id, message);
                    return 0;
                }
                void *reply = NULL;
                rc = allocate_next(source, &reply, reply_size, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, reply_size);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) {
                        display_state = staged;
                        record("DISPLAY_REPLY", id, message, 0, __builtin_return_address(0));
                        free_next(id, message);
                        return 0;
                    }
                    free_next(source, reply);
                }
                record("DISPLAY_REPLY_FAIL", id, message, rc, __builtin_return_address(0));
                return rc;
            }
        }
        if (head[0] == 0x200du && head[1] == 0x16au && source && (source >> 28) == 8) {
            unsigned char wire[18];
            int rc = display_info_reply(&virtual_display, (const unsigned char *)message, size, wire);
            if (!rc) {
                void *reply = NULL;
                rc = allocate_next(source, &reply, 18, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, 18);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) {
                        record("BB_DISPLAY_INFO_REPLY", id, message, 0, __builtin_return_address(0));
                        free_next(id, message);
                        /* A7C2 delivers the BB output-ready fulfilment late, after the
                           display geometry is known, so it cannot be mistaken for a
                           reply on the same queue. */
                        if (getenv("A7CR_BB_READY")) {
                            static int ready_sent;
                            if (!ready_sent) {
                                void *ev = NULL;
                                if (!allocate_next(id, &ev, 48, 1) && ev) {
                                    unsigned char *b = ev;
                                    for (int i = 0; i < 48; i++) b[i] = 0;
                                    b[0] = 0x03; b[1] = 0x20;
                                    b[2] = 0x01; b[3] = 0x82;
                                    b[4] = 48; b[10] = 3;
                                    set_source_next(ev, 0x92840747u);
                                    if (!send_next(id, ev)) ready_sent = 1;
                                    else free_next(id, ev);
                                    record("BB_READY_EVENT", id, ev, ready_sent, __builtin_return_address(0));
                                }
                            }
                        }
                        return 0;
                    }
                    free_next(source, reply);
                }
            }
            record("BB_DISPLAY_INFO_FAIL", id, message, rc, __builtin_return_address(0));
            return rc;
        }
        if (head[0] == 0x200du && source && (source >> 28) == 8 &&
            (head[1] == 0x161u || head[1] == 0x13du || head[1] == 0x11au ||
             head[1] == 0x14cu || head[1] == 0x147u)) {
            unsigned char wire[12];
            int rc = head[1] == 0x161u ? prop_161_reply((const unsigned char *)message, size, wire)
                   : head[1] == 0x13du ? prop_13d_reply((const unsigned char *)message, size, wire)
                   : head[1] == 0x11au ? prop_11a_reply((const unsigned char *)message, size, wire)
                   : head[1] == 0x14cu ? yuv_layout_reply((const unsigned char *)message, size, wire)
                                      : plane_config_reply((const unsigned char *)message, size, wire);
            if (!rc) {
                void *reply = NULL;
                rc = allocate_next(source, &reply, 12, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, 12);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) { record("BB_PROP_REPLY", id, message, 0, __builtin_return_address(0));
                               free_next(id, message); return 0; }
                    free_next(source, reply);
                }
            }
            record("BB_PROP_FAIL", id, message, rc, __builtin_return_address(0));
            return rc;
        }
        if (head[0] == 0x200du && (head[1] == 0x32du || head[1] == 0x32fu) &&
            source && (source >> 28) == 8) {
            unsigned char wire[12];
            pthread_mutex_lock(&hdmi_mutex);
            struct a7cr_hdmi_config staged = hdmi_config;
            int rc = a7cr_hdmi_config_reply(&staged, message, size, wire);
            pthread_mutex_unlock(&hdmi_mutex);
            if (!rc) {
                void *reply = NULL;
                rc = allocate_next(source, &reply, sizeof wire, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, sizeof wire);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) {
                        hdmi_config = staged;
                        record("BB_HDMI_PARAM_REPLY", id, message, 0, __builtin_return_address(0));
                        free_next(id, message);
                        return 0;
                    }
                    free_next(source, reply);
                }
            }
            record("BB_HDMI_PARAM_FAIL", id, message, rc, __builtin_return_address(0));
            return rc;
        }
        /* Last resort for any 0x200d command this model does not know: accept and
           drop so the caller's send succeeds (a failed send aborts the worker at
           bb_ipsx:906). Logged as virtual; the waiter will block, which is visible
           in the RECV_WAIT log instead of a crash. */
        if (head[0] == 0x200du && source && (source >> 28) == 8) {
            static unsigned unhandled;
            if (unhandled++ < 64) record("BB_UNHANDLED_VIRTUAL", id, message, 0, __builtin_return_address(0));
            free_next(id, message);
            return 0;
        }
        /* Fallback for BB/display requests this model does not otherwise serve
           (measured A7CR: 200d/142, /15a, /145, /165, /33f, /330). The senders block
           on their own source queue and nothing on QEMU ever answers, so the cold-boot
           step never returns. A7C2 solves the same class with a virtual echo endpoint;
           this echo is marked VIRTUAL and must not be read as hardware behaviour. */
        /* Opt-in only: a generic echo advances the boot but then trips reply
           validation (measured bb_ipsx:906 ASSERT_FRAME 0x34e5c60), so the default
           profile does not invent completions. */
        /* Unknown BB/display commands: consuming without a reply keeps the sender
           waiting instead of aborting the whole worker (a failed send asserts at
           bb_ipsx:906). --bb-echo additionally invents a completion, which the app
           may later reject; both paths are logged as virtual. */
        if (!getenv("A7CR_BB_ECHO") && head[0] == 0x200du && source && (source >> 28) == 8) {
            static unsigned dropped;
            if (dropped++ < 64) record("BB_DROPPED_VIRTUAL", id, message, 0, __builtin_return_address(0));
            free_next(id, message);
            return 0;
        }
        if (getenv("A7CR_BB_ECHO") && head[0] == 0x200du && source && (source >> 28) == 8 && size >= 4) {
            static unsigned echo_count;
            if (echo_count < 64) {
                unsigned char wire[12];
                unsigned cmd = (unsigned)head[1] | 0x1000u;
                memset(wire, 0, sizeof wire);
                wire[0] = 0x0d; wire[1] = 0x20;
                wire[2] = cmd & 0xff; wire[3] = cmd >> 8;
                wire[4] = 12;
                wire[6] = (unsigned char)head[3];
                wire[7] = (unsigned char)(head[3] >> 8);
                void *reply = NULL;
                int rc = allocate_next(source, &reply, 12, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, 12);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) {
                        echo_count++;
                        record("BB_ECHO_REPLY_VIRTUAL", id, message, 0, __builtin_return_address(0));
                        free_next(id, message);
                        return 0;
                    }
                    free_next(source, reply);
                }
                record("BB_ECHO_FAIL", id, message, rc, __builtin_return_address(0));
                return rc;
            }
        }
    }
    if (id == 0x909a015au && message && size_next && size_next(message) >= 12 &&
        source_next && allocate_next && set_source_next && send_next && free_next) {
        const unsigned short *h = message;
        unsigned source = source_next(message);
        /* A7C2-verified: the 0x2500/0x102 (premium photo) and 0x2500/0x109 (HDMI pin)
           completions are served directly; refusing them is fatal for the BB wrapper
           (measured A7CR: HDMI_NO_OBSERVER -1020 -> assert at bb_ipsx:906). */
        /* The 0x2500 HDMI family is sent to this SID as well (measured
           2500/0101 {…,06,05}: the HDMI format parameter). Route it through the
           verified display model before the photo/pin special cases. */
        if (h[0] == 0x2500u && source && (source >> 28) == 8) {
            unsigned char wire[24];
            unsigned reply_size = 0;
            struct a7cr_display_state staged = display_state;
            int rc;
            pthread_mutex_lock(&hdmi_mutex);
            rc = a7cr_display_reply(&staged, message, size_next(message), wire, &reply_size);
            pthread_mutex_unlock(&hdmi_mutex);
            if (!rc && reply_size) {
                void *reply = NULL;
                rc = allocate_next(source, &reply, reply_size, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, reply_size);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) {
                        display_state = staged;
                        record("HDMI_PIN_DISPLAY_REPLY", id, message, 0, __builtin_return_address(0));
                        free_next(id, message);
                        return 0;
                    }
                    free_next(source, reply);
                }
                record("HDMI_PIN_DISPLAY_FAIL", id, message, rc, __builtin_return_address(0));
                return rc;
            }
            if (!rc) {
                display_state = staged;
                record("HDMI_PIN_DISPLAY_CONSUMED", id, message, 0, __builtin_return_address(0));
                free_next(id, message);
                return 0;
            }
        }
        if (h[0] == 0x2500u && (h[1] == 0x102u || h[1] == 0x109u) &&
            source && (source >> 28) == 8) {
            unsigned char wire[12];
            int rc;
            if (h[1] == 0x109u) rc = pin_hdmi_reply((const unsigned char *)message, size_next(message), wire);
            else {
                pthread_mutex_lock(&hdmi_mutex);
                struct a7cr_hdmi_config staged = hdmi_config;
                rc = a7cr_hdmi_config_reply(&staged, message, size_next(message), wire);
                if (!rc) hdmi_config = staged;
                pthread_mutex_unlock(&hdmi_mutex);
            }
            if (!rc) {
                void *reply = NULL;
                rc = allocate_next(source, &reply, 12, 1);
                if (!rc && reply) {
                    memcpy(reply, wire, 12);
                    set_source_next(reply, id);
                    rc = send_next(source, reply);
                    if (!rc) {
                        record(h[1] == 0x109u ? "HDMI_PIN_REPLY" : "HDMI_PHOTO_REPLY",
                               id, message, 0, __builtin_return_address(0));
                        free_next(id, message);
                        return 0;
                    }
                    free_next(source, reply);
                }
            }
            record("HDMI_PHOTO_FAIL", id, message, rc, __builtin_return_address(0));
            return rc;
        }
    }
    if (id == 0x909a015au) {
        arm();
        record("HDMI_REQUEST", id, message, 0, __builtin_return_address(0));
        if (getenv("A7CR_HDMI_OBSERVER") && size_next && source_next &&
            allocate_next && set_source_next && free_next && send_next) {
            unsigned char wire[12];
            unsigned staged_observer = hdmi_observer;
            unsigned size = message ? size_next(message) : 0;
            int rc = a7cr_hdmi_register(&staged_observer, message, size, wire);
            if (rc) record("HDMI_REGISTER_REJECT", id, message, rc, __builtin_return_address(0));
            unsigned source = message ? source_next(message) : 0;
            if (!rc && (source >> 28) == 8) {
                void *reply = NULL;
                rc = allocate_next(source, &reply, sizeof wire, 1);
                if (rc || !reply) return rc ? rc : -1021;
                memcpy(reply, wire, sizeof wire);
                set_source_next(reply, id);
                rc = send_next(source, reply);
                record("HDMI_REGISTER_COMPLETE", source, rc ? reply : NULL, rc, __builtin_return_address(0));
                if (rc) { free_next(source, reply); return rc; }
                hdmi_observer = staged_observer;
                free_next(id, message);
                return 0;
            }
        }
    }
    if (id == 0x912503d0u && message && size_next) {
        unsigned size = size_next(message);
        unsigned char wire[8];
        record("UPDATER_REQUEST", id, message, 0, __builtin_return_address(0));
        if (size == 20 && *(unsigned *)message == 0 && getenv("A7CR_UPDATER_CLOSE")) {
            record("LENS_VERSION_UNAVAILABLE", id, message, -1020, __builtin_return_address(0));
            return -1020;
        }
        if (size < 4 || *(unsigned *)message != 4)
            __atomic_store_n(&updater_touched, 1, __ATOMIC_RELEASE);
        if (getenv("A7CR_UPDATER_CLOSE") && source_next && allocate_next &&
            set_source_next && free_next && send_next &&
            !a7cr_updater_close(__atomic_load_n(&updater_touched, __ATOMIC_ACQUIRE), message, size, wire)) {
            unsigned source = source_next(message);
            if (!source || (source & 0x70000000u)) return -1024;
            void *reply = NULL;
            int rc = allocate_next(source, &reply, sizeof wire, 1);
            if (rc || !reply) return rc ? rc : -1021;
            memcpy(reply, wire, sizeof wire);
            set_source_next(reply, id);
            rc = send_next(source, reply);
            record("UPDATER_EMPTY_CLOSED", source, rc ? reply : NULL, rc, __builtin_return_address(0));
            if (rc) { free_next(source, reply); return rc; }
            free_next(id, message);
            return 0;
        }
    }
    if (id == 0x5503e0u || (message && size_next && size_next(message) >= 4 &&
        (*(unsigned *)message == 0x920143u || *(unsigned *)message == 0x920145u))) {
        if (__atomic_fetch_add(&events, 1, __ATOMIC_RELAXED) < 150)
            record("SEND", id, message, 0, __builtin_return_address(0));
    }
    if (getenv("A7CR_DISPLAY_MODEL") && message && size_next && size_next(message) >= 8 &&
        ((id == 0x92840747u && (((const unsigned short *)message)[1] == 0x169 ||
                                  ((const unsigned short *)message)[1] == 0x13c ||
                                  ((const unsigned short *)message)[1] == 0x118 ||
                                  ((const unsigned short *)message)[1] == 0x119 ||
                                  ((const unsigned short *)message)[1] == 0x11a ||
                                  ((const unsigned short *)message)[1] == 0x158 ||
                                  ((const unsigned short *)message)[1] == 0x14b ||
                                  ((const unsigned short *)message)[1] == 0x146 ||
                                  ((const unsigned short *)message)[1] == 0x160 ||
                                  ((const unsigned short *)message)[1] == 0x141 ||
                                  ((const unsigned short *)message)[1] == 0x159 ||
                                  ((const unsigned short *)message)[1] == 0x15f ||
                                  ((const unsigned short *)message)[1] == 0x11b ||
                                  ((const unsigned short *)message)[1] == 0x144 ||
                                  ((const unsigned short *)message)[1] == 0x164 ||
                                  ((const unsigned short *)message)[1] == 0x14f)) ||
         (id == 0x909c015bu && ((const unsigned short *)message)[1] == 0x101) ||
         (id == 0x909a015au && (((const unsigned short *)message)[1] == 0x109 ||
                                  ((const unsigned short *)message)[1] == 0x10a ||
                                  ((const unsigned short *)message)[1] == 0x101 ||
                                  ((const unsigned short *)message)[1] == 0x117)))) {
        if (!allocate_next || !free_next || !source_next || !set_source_next || !send_next) return -1021;
        unsigned source = source_next(message), size = 0;
        if (!source || (source & 0x70000000u)) return -1024;
        unsigned char wire[18];
        if (((const unsigned short *)message)[1] == 0x146) {
            const unsigned char *raw = message;
            unsigned bytes = size_next(message);
            for (unsigned offset = 0; offset < bytes && offset < 584; offset += 32) {
                char line[180];
                int n = snprintf(line, sizeof line, "DISPLAY_WIRE offset=%u raw=", offset);
                for (unsigned i = offset; i < bytes && i < offset + 32; i++)
                    n += snprintf(line + n, sizeof line - n, "%02x", raw[i]);
                line[n++] = '\n';
                if (fd >= 0) (void)!write(fd, line, n);
            }
        }
        pthread_mutex_lock(&hdmi_mutex);
        struct a7cr_display_state staged = display_state;
        int rc = a7cr_display_reply(&staged, message, size_next(message), wire, &size);
        if (rc) { pthread_mutex_unlock(&hdmi_mutex); return rc; }
        void *reply = NULL;
        if (size) {
            rc = allocate_next(source, &reply, size, 1);
            if (rc || !reply) { pthread_mutex_unlock(&hdmi_mutex); return rc ? rc : -1021; }
            memcpy(reply, wire, size);
            set_source_next(reply, id);
            record("DISPLAY_REPLY", id, reply, 0, __builtin_return_address(0));
            rc = send_next(source, reply);
        }
        if (!rc) display_state = staged;
        pthread_mutex_unlock(&hdmi_mutex);
        if (rc) { if (reply) free_next(source, reply); return rc; }
        record("DISPLAY_STORED", id, message, 0, __builtin_return_address(0));
        free_next(id, message);
        return 0;
    }
    if (id == 0x00930101u && message && size_next) {
        record("SA_ADDRESS_REQUEST", id, message, 0, __builtin_return_address(0));
        unsigned size = size_next(message);
        const unsigned char *raw = message;
        if (getenv("A7CR_SA_ADDRESS") && size >= 80 && raw[0] == 0x50 && raw[1] == 0xb8 &&
            allocate_next && free_next && set_source_next && send_next) {
            unsigned source = ((const unsigned *)message)[2];
            if (((const unsigned *)message)[3] || !source || (source & 0x70000000u)) return -1024;
            void *reply = NULL;
            int rc = allocate_next(source, &reply, 80, 1);
            if (rc || !reply) return rc ? rc : -1021;
            rc = sa_address_reply(raw, reply);
            if (rc) { free_next(source, reply); return rc; }
            record("SA_ADDRESS_RESULT", id, reply, 0, __builtin_return_address(0));
            set_source_next(reply, id);
            rc = send_next(source, reply);
            if (rc) { free_next(source, reply); return rc; }
            free_next(id, message);
            return 0;
        }
    }
    if (getenv("A7CR_DISPLAY_MODEL") && id == 0x90280964u) {
        /* libInfraOptionInstall+17c60 branches to its own Backup fallback when
         * this absent CP time service reports failure; retain caller ownership. */
        record("CP_TIME_UNAVAILABLE", id, message, -1020, __builtin_return_address(0));
        return -1020;
    }
    if (getenv("A7CR_DISPLAY_MODEL") && id == 0x90040193u && message && size_next &&
        size_next(message) >= 4 && ((const unsigned short *)message)[1] == 0x403d &&
        allocate_next && free_next && source_next && set_source_next && send_next) {
        unsigned source = source_next(message);
        if (source != 0x80020002u) return -1024;
        unsigned char wire[12];
        pthread_mutex_lock(&hdmi_mutex);
        struct a7cr_release_state staged = release_state;
        int rc = a7cr_release_reply(&staged, message, size_next(message), wire);
        record("RELEASE_REQUEST", id, message, rc, __builtin_return_address(0));
        if (rc) { pthread_mutex_unlock(&hdmi_mutex); return rc; }
        void *reply = NULL;
        rc = allocate_next(source, &reply, sizeof wire, 1);
        if (rc || !reply) { pthread_mutex_unlock(&hdmi_mutex); return rc ? rc : -1021; }
        memcpy(reply, wire, sizeof wire); set_source_next(reply, id);
        record("RELEASE_REPLY", id, reply, 0, __builtin_return_address(0));
        rc = send_next(source, reply);
        if (!rc) release_state = staged;
        pthread_mutex_unlock(&hdmi_mutex);
        if (rc) { free_next(source, reply); return rc; }
        free_next(id, message);
        return 0;
    }
    if (getenv("A7CR_DISPLAY_MODEL") && id == 0x9059000eu && message && size_next &&
        size_next(message) >= 28 && ((const unsigned short *)message)[13] == 0x205 &&
        source_next && allocate_next && free_next && set_source_next && send_next) {
        unsigned source = source_next(message);
        if (!source || (source & 0x70000000u)) return -1024;
        unsigned char wire[36];
        pthread_mutex_lock(&hdmi_mutex);
        struct a7cr_timecode_state staged = timecode_state;
        int rc = a7cr_timecode_reply(&staged, message, size_next(message), wire);
        record("TIMECODE_REQUEST", id, message, rc, __builtin_return_address(0));
        if (rc) { pthread_mutex_unlock(&hdmi_mutex); return rc; }
        void *reply = NULL;
        rc = allocate_next(source, &reply, sizeof wire, 1);
        if (rc || !reply) { pthread_mutex_unlock(&hdmi_mutex); return rc ? rc : -1021; }
        memcpy(reply, wire, sizeof wire); set_source_next(reply, id);
        record("TIMECODE_REPLY", id, reply, 0, __builtin_return_address(0));
        rc = send_next(source, reply);
        if (!rc) timecode_state = staged;
        pthread_mutex_unlock(&hdmi_mutex);
        if (rc) { free_next(source, reply); return rc; }
        free_next(id, message);
        return 0;
    }
    if (message && size_next && size_next(message) == 48 &&
        ((const unsigned *)message)[1] == 0xa0a0a0a0u &&
        ((const unsigned short *)message)[12] == 0x1000 && ((const unsigned short *)message)[13] == 0) {
        const unsigned *key = (const unsigned *)message + 8;
        record("PIN_GET_KEYS", id, message, 0, __builtin_return_address(0));
        char detail[220];int n=snprintf(detail,sizeof detail,"PIN_QUERY destination=%#x type=%u dir=%u index=%u owner=%#x\n",id,key[0],key[1],key[2],key[3]);
        if(fd>=0 && n>0 && n<(int)sizeof detail)(void)!write(fd,detail,n);
    }
    if (getenv("A7CR_DISPLAY_MODEL") && a7cr_pin_handles(id) && message && size_next &&
        size_next(message) >= 28 && (((const unsigned short *)message)[13] == 0 ||
                                   ((const unsigned short *)message)[13] == 1)) {
        int pin_rc = a7cr_pin_dispatch(id, message);
        record("PIN_DISPATCH", id, message, pin_rc, __builtin_return_address(0));
        return pin_rc;
    }
    if (id == 0x9284074au && message && size_next && size_next(message) == 48) {
        const unsigned *words = message;
        char text[240];
        int n=snprintf(text,sizeof text,"PIN_GET_REQUEST keys=%u,%u,%u,%#x header=%08x,%08x,%08x,%08x\n",
                       words[8],words[9],words[10],words[11],words[6],words[7],words[2],words[3]);
        if(fd>=0 && n>0)(void)!write(fd,text,n);
    }
    if (getenv("A7CR_CAPID_STORAGE") && (id == 0x9004015eu || id == 0x92850750u))
        return a7cr_capid_send(id, message);
    if (getenv("A7CR_DMM_STORAGE") && id == 0x9061003cu)
        return a7cr_dmm_send(message);
    if ((id & 0xf0000000u) == 0x90000000u && id != 0x92b4086fu && id != 0x92a208fcu &&
        __atomic_fetch_add(&remote_sends, 1, __ATOMIC_RELAXED) < 80)
        record("REMOTE_SEND", id, message, 0, __builtin_return_address(0));
    int rc = send_next ? send_next(id, message) : -38;
    /* A failed original send is what send_and_wait_cmp_i turns into a model-system
       assert; record it so the missing model is visible instead of inferred. */
    if (rc < 0) {
        Dl_info info = {0};
        void *caller = __builtin_return_address(0);
        (void)info;
        record("SEND_FAIL", id, message, rc, caller);
    }
    return rc;
}

int osal_free_msg(unsigned destination, void *message)
{
    setup();
    if (!free_next) return -38;
    int rc;
    if (a7cr_pin_release(destination, message, free_next, &rc)) return rc;
    return free_next(destination, message);
}

int pthread_cond_timedwait(pthread_cond_t *condition, pthread_mutex_t *mutex,
                           const struct timespec *deadline)
{
    static int (*next)(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
    static __thread int selected, inspected;
    if (!next) next = dlsym(RTLD_NEXT, "pthread_cond_timedwait");
    if (!selected) {
        char comm[32] = {0};
        int f = open("/proc/thread-self/comm", O_RDONLY);
        if (f >= 0) { (void)!read(f, comm, sizeof comm - 1); close(f); }
        selected = strstr(comm, "IMD-RM") ? 2 : 1;
    }
    if (selected == 2 && inspected < 12) {
        struct timeval now;
        gettimeofday(&now, NULL);
        char text[240];
        int n = snprintf(text, sizeof text, "MEDIA_TIMED_WAIT begin=%ld.%06ld deadline=%ld.%09ld\n",
                         now.tv_sec, now.tv_usec, deadline->tv_sec, deadline->tv_nsec);
        if (fd >= 0 && n > 0) (void)!write(fd, text, n);
    }
    int rc = next ? next(condition, mutex, deadline) : -38;
    if (selected == 2 && inspected++ < 12) record("MEDIA_TIMED_RETURN", 0, NULL, rc, __builtin_return_address(0));
    return rc;
}

static int (*stat_next)(unsigned, unsigned *);
/* The BB wrapper asserts when a queue it needs has no owner; name it. */
int osal_stat_msgq(unsigned id, unsigned *state)
{
    if (!stat_next) stat_next = dlsym(RTLD_NEXT, "osal_stat_msgq");
    int rc = stat_next ? stat_next(id, state) : -38;
    if (rc) {
        Dl_info info = {0};
        void *caller = __builtin_return_address(0);
        (void)info;
        record("STATQ_FAIL", id, NULL, rc, caller);
    }
    return rc;
}

int osal_snd_msg(unsigned id, void *message)
{
    int rc = osal_snd_msg_impl(id, message);
    /* Any non-zero result reaches the original wrapper as a fatal model-system error. */
    if (rc) record("SND_RESULT_NONZERO", id, message, rc, __builtin_return_address(0));
    return rc;
}

static int (*sync_direct_next)(unsigned, void *);
/* send_no_wait_i uses this direct variant; a failure there asserts at bb_ipsx:949. */
int osal_snd_sync_direct(unsigned id, void *message)
{
    if (!sync_direct_next) sync_direct_next = dlsym(RTLD_NEXT, "osal_snd_sync_direct");
    int rc = sync_direct_next ? sync_direct_next(id, message) : -38;
    if (rc < 0) record("SND_DIRECT_FAIL", id, message, rc, __builtin_return_address(0));
    return rc;
}

int osal_snd_sync_msg(unsigned id, void *message)
{
    setup();
    /* 0x3e014d is the kernel-backed backup reader: it retries by design and would
       otherwise exhaust the log budget before the interesting cold-boot syncs. */
    if (id != 0x80924127u && id != 0x003e014du && message && size_next &&
        size_next(message) >= 4 &&
        __atomic_fetch_add(&sync_logs, 1, __ATOMIC_RELAXED) < 400)
        record("SYNC_REQUEST", id, message, 0, __builtin_return_address(0));
    int rc = sync_next ? sync_next(id, message) : -38;
    if (id == 0x80924127u && (rc || upm_logs++ < 3))
        record("UPM_BOOT_INFO", id, message, rc, __builtin_return_address(0));
    if (id == 0x004b024eu)
        record("ORIGINAL_VERSION", id, message, rc, __builtin_return_address(0));
    return rc;
}
