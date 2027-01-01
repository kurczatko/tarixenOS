/*
* prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
* prosze nie kraść
* 2026
* kurczatkojestslodkie@gmail.com
*/

#include <kernel/core/proces.h>
#include <kernel/sys/timer.h>
#include <kernel/memory/idt.h>
#include <kernel/memory/gdt.h>
#include <printf/kprint.h>

/* 1 = wypisuj kazde przelaczenie kontekstu (kprint w przerwaniu - tylko do debugowania) */
#define SCHED_TRACE 0
#define SCHED_STACK_WORDS 4096U
#define SCHED_STACK_MAGIC 0x57ACCA4EU
#define OKNO_REFRESH_NS 16000000ULL
#define OKNO_REFRESH_TICKS ((OKNO_REFRESH_NS + (uint64_t)TICK_NS - 1ULL) / (uint64_t)TICK_NS)

#define OOM_ADJ_MIN    (-1000)
#define OOM_ADJ_MAX    (1000)
#define OOM_ADJ_IMMUNE (-1000)

typedef uint32_t (*oom_shrinker_fn)(uint32_t want_pages, void *ctx);

typedef void (*oom_log_fn)(const char *name, uint32_t pid, uint32_t score_permille,
                           uint32_t rss_pages, const char *reason);

struct oom_stats {
    uint32_t kills;
    uint32_t proactive_kills;
    uint32_t alloc_failures;
    uint32_t shrinker_saves;
    uint32_t last_pid;
    uint32_t last_score;
    uint64_t last_tick;
};

void oom_account(struct proces *p, int32_t delta_pages);
void oom_account_current(int32_t delta_pages);
void *oom_alloc_frame(void);
int oom_kill_for_memory(uint32_t want_pages, const char *reason);
int oom_register_shrinker(oom_shrinker_fn fn, void *ctx);
void oom_set_logger(oom_log_fn fn);
void oom_set_watermarks(uint32_t low_permille, uint32_t min_permille);
void oom_get_stats(struct oom_stats *out);
int proces_set_oom_adj(uint32_t pid, int32_t adj);
int32_t proces_get_oom_adj(uint32_t pid);
uint32_t proces_get_oom_score(uint32_t pid);

/* ------------------------------------------------------------------------- */
/* Stale                                                                     */
/* ------------------------------------------------------------------------- */

#define SCHED_CPU_PERF 0U
#define SCHED_CPU_EFF 1U
#define SCHED_CAP_PERF 1024U
#define SCHED_CAP_EFF 512U
#define SCHED_BALANCE_INTERVAL 8U          /* potega dwojki */
#define SCHED_ENERGY_INTERVAL 64U          /* potega dwojki */
#define SCHED_PARK_IDLE_TICKS 200U
#define SCHED_PERF_DEMAND_UTIL 300U
#define SCHED_EFF_TASK_UTIL 160U
#define SCHED_DOWNMIGRATE_UTIL 96U         /* histereza: zejscie na E-core tylko dla brdzo malych zadan */
#define SCHED_NEW_TASK_UTIL 256U
#define SCHED_PULL_SCAN_LIMIT 16U

#define SCHED_MIN_WEIGHT 32U               /* waga zadania o util=0 (zeby liczyly sie tez lekkie) */
#define SCHED_IMBALANCE_MARGIN 256U        /* o ile cudze obciazenie musi byc wieksze, by ciagnac */
#define SCHED_WAKE_PARKED_COST 768U        /* koszt obudzenia zaparkowanego rdzenia w select_cpu */
#define SCHED_IDLE_BONUS 64U
#define SCHED_CACHE_BONUS_HOT 96U
#define SCHED_CACHE_BONUS_COLD 32U
#define SCHED_CACHE_HOT_TICKS 16U

/* Model energii (tryb EAS): koszt energii na jednostke pracy, P-core = 1024 (1.0).
 * Wartosci domyslne dla E-core ~ 1/3 energii na instrukcje; mozna nadpisac cpu_set_energy(). */
#define SCHED_EPU_PERF 1024U
#define SCHED_EPU_EFF 320U
#define SCHED_EFF_LEAN_PENALTY 256U        /* zadanie o util >= EFF_TASK_UTIL woli P-core, chyba ze ten jest zajety */
#define SCHED_OVERCOMMIT_COST 2048U        /* kara za przekroczenie ~80% pojemnosci rdzenia po dolozeniu zadania */

#define SCHED_SMT_PENALTY 160U

#define SCHED_VRUNTIME_CREDIT (2ULL * (uint64_t)TICK_NS)
#define SCHED_VRUNTIME_MAXLAG (16ULL * (uint64_t)TICK_NS)

/* OOM killer */
#define OOM_CHECK_INTERVAL 16U
#define OOM_LOW_PERMILLE 20U
#define OOM_MIN_PERMILLE 8U
#define OOM_PRESSURE_SAMPLES 3U
#define OOM_VICTIM_TIMEOUT_TICKS 500ULL
#define OOM_COOLDOWN_TICKS 50ULL
#define OOM_PT_PAGES 3U
#define OOM_MAX_SHRINKERS 8U
#define OOM_ALLOC_RETRIES 4U
#define OOM_WAIT_SPINS 50000U
#define OOM_FALLBACK_TOTAL_PAGES 32768U

#define NO_CPU 0xFFFFFFFFU
#define PRIO_WORDS ((NR_PRIORITIES + 31) / 32)

static_assert(SMP_MAX_CPUS <= 32, "maski CPU sa 32-bitowe");
/* kontekst_przywroc (asm) czyta ESP spod offsetu 0, a CR3 spod offsetu 0x48 */
static_assert(__builtin_offsetof(struct proces, regs.esp) == 0, "asm oczekuje regs.esp pod offsetem 0");
static_assert(__builtin_offsetof(struct proces, page_directory) == 0x48, "asm oczekuje page_directory pod 0x48");

void sched_enqueue(struct proces *p);
void sched_dequeue(struct proces *p, uint32_t cpu);
void sched_finish_switch(uint32_t cpu);
void proces_sleep_until(uint64_t ticks);
void sched_init_cpu_idle(uint32_t c);
static int sched_try_dequeue(struct proces *p);
static void proces_free_user_space(uint32_t *pd);
static void oom_init(void);
static void oom_tick(uint64_t now);
static void oom_reap_current(uint32_t cpu);
extern void smp_send_resched_ipi(uint32_t cpu) __attribute__((weak));

/* ------------------------------------------------------------------------- */
/* Dane globalne                                                             */
/* ------------------------------------------------------------------------- */

struct cl_u64 { volatile uint64_t v; } __attribute__((aligned(64)));
struct cl_u32 { uint32_t v; } __attribute__((aligned(64)));
struct cl_ptr { struct proces *v; } __attribute__((aligned(64)));

static struct cl_u64 g_ticks;
static struct cl_u32 g_tick_seq;
static struct cl_u32 g_busy;
static struct cl_u32 g_over;
static struct cl_u32 g_parked;
#define global_ticks    (ticks_read())
#define rq_busy_mask    (g_busy.v)    /* bit c = kolejka c ma zadania (aktualizowane pod blokada kolejki) */
#define cpu_over_mask   (g_over.v)    /* bit c = CPU przeciazony (tryb EAS wylaczony, wraca klasyczne rownowazenie) */
#define cpu_parked_mask (g_parked.v)

/* Na i386 odczyt 64 bitow nie jest atomowy - seqlock chroni przed "rozerwana" wartoscia. */
static inline uint64_t ticks_read(void) {
    uint32_t s;
    uint64_t v;
    do {
        s = __atomic_load_n(&g_tick_seq.v, __ATOMIC_ACQUIRE);
        v = g_ticks.v;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
    } while ((s & 1U) || s != __atomic_load_n(&g_tick_seq.v, __ATOMIC_RELAXED));
    return v;
}

/* Jedyny piszacy: CPU 0 w proces_tick (z wylaczonymi przerwaniami). */
static inline void ticks_inc(void) {
    __atomic_fetch_add(&g_tick_seq.v, 1U, __ATOMIC_ACQ_REL);
    g_ticks.v = g_ticks.v + 1ULL;
    __atomic_fetch_add(&g_tick_seq.v, 1U, __ATOMIC_RELEASE);
}

struct proces process_table[MAX_PROCESSES];
struct proces *current_cpu[SMP_MAX_CPUS] = {0};
struct proces *current_process = 0;        /* UWAGA: jedna zmienna dla wszystkich CPU - na SMP uzywaj proces_aktualny() */

static uint32_t next_pid = 1;
static uint32_t process_count = 0;
static uint32_t kernel_page_dir_phys = 0;
uint32_t smp_cpu_count = 1;
uint32_t cpu_online_mask = 1;
uint32_t smp_this_cpu = 0;                 /* nieuzywane przez scheduler (zostaje dla zgodnosci) */

static uint32_t user_kernel_stacks[MAX_PROCESSES][SCHED_STACK_WORDS] __attribute__((aligned(16)));

/* Mapowanie APIC ID <-> numer logiczny CPU. Wartosci przesuniete o 1 (0 = brak). */
static uint32_t cpu_apic[SMP_MAX_CPUS];
static uint8_t apic_cpu[256];

/* Ticket lock: uczciwy, bez glodzenia rdzeni przy rywalizacji. */
typedef union {
    uint32_t all;
    struct {
        volatile uint16_t next;
        volatile uint16_t owner;
    } t;
} tlock_t;

struct runqueue {
    uint32_t prio_bitmap[PRIO_WORDS];
    struct proces *prio_head[NR_PRIORITIES];
    struct proces *prio_tail[NR_PRIORITIES];
    uint32_t nr_running;
    uint32_t util_sum;     /* suma util zadan w kolejce (bez biezacego) */
    uint32_t nr_perf;      /* ile zadan w kolejce zada wydajnosci (util >= PERF_DEMAND) */
    uint64_t min_vruntime;
    tlock_t lock;
} __attribute__((aligned(64)));

struct cpu_meta_t {
    uint32_t type;
    uint32_t capacity;
    uint32_t inv_cap;      /* (1<<20)/capacity: dzielenie przez pojemnosc zamienione na mnozenie */
    uint32_t epu;          /* koszt energii na jednostke pracy (1024 = P-core) */
    uint32_t core_tag;
    uint32_t smt_mask;
    uint32_t util __attribute__((aligned(64)));
    uint32_t idle_ticks;
} __attribute__((aligned(64)));

struct proces_ext {
    uint32_t affinity;
    uint32_t util;         /* util niezalezne od rdzenia: skalowane pojemnoscia CPU (jak PELT w Linuxie) */
    uint64_t util_stamp;
    uint32_t on_cpu;       /* 1 = zadanie jest/bylo jeszcze wykonywane na jakims CPU (przelaczenie niedokonczone) */
    uint32_t rq_cpu;       /* w ktorej kolejce siedzi (NO_CPU = w zadnej); zmieniane pod blokada kolejki */
    uint32_t migrate_to;   /* zadanie aktualnie dzialajace ma sie przeniesc na ten CPU */
    uint32_t qutil;        /* util zapamietane przy wstawieniu do kolejki */
    uint32_t qperf;
    int32_t qprio;
    uint32_t *reap_pd;
    int32_t oom_adj;
    uint32_t rss_pages;
    uint32_t oom_doomed;
    uint32_t oom_skip;
    uint32_t okno_event;   /* wybudzenie, ktore przyszlo, zanim proces okna zasnal */
};

static struct runqueue cpu_rq[SMP_MAX_CPUS];
static struct cpu_meta_t cpu_meta[SMP_MAX_CPUS];
static struct proces_ext proc_ext[MAX_PROCESSES];
static uint32_t max_cap = SCHED_CAP_PERF;
static struct cl_ptr last_prev_s[SMP_MAX_CPUS];

static struct proces *wait_head = 0;
static struct proces *wait_tail = 0;
static struct proces *sleep_head = 0;
static struct proces *sleep_tail = 0;
static tlock_t waitq_lock;   /* chroni listy oczekiwania ORAZ przejscia blokada/wybudzenie/zabicie */
static tlock_t table_lock;
static struct proces *idle_task[SMP_MAX_CPUS] = {0};

/* ------------------------------------------------------------------------- */
/* Identyfikacja CPU                                                         */
/* ------------------------------------------------------------------------- */

static inline void cpuid_raw(uint32_t leaf, uint32_t sub, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
    __asm__ volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d) : "a"(leaf), "c"(sub));
}

static inline uint32_t apic_id_raw(void) {
    uint32_t a, b, c, d;
    cpuid_raw(1, 0, &a, &b, &c, &d);
    return b >> 24;
}

/* Dla kodu SMP: mozna z gory przypisac numery (np. z ACPI MADT) przed startem AP. */
void sched_bind_apic_id(uint32_t cpu, uint32_t apic_id) {
    if (cpu >= SMP_MAX_CPUS || apic_id > 255U) return;
    cpu_apic[cpu] = apic_id + 1U;
    __atomic_store_n(&apic_cpu[apic_id], (uint8_t)(cpu + 1U), __ATOMIC_RELEASE);
}

/* APIC ID dla numeru logicznego (np. do wysylania IPI). */
uint32_t sched_cpu_apic_id(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS || !cpu_apic[cpu]) return 0xFFFFFFFFU;
    return cpu_apic[cpu] - 1U;
}

/* Przydziela pierwszy wolny numer logiczny rdzeniowi, ktory jeszcze go nie ma. */
static int sched_bind_this_cpu(void) {
    uint32_t id = apic_id_raw();
    if (__atomic_load_n(&apic_cpu[id], __ATOMIC_ACQUIRE)) return 1;
    for (uint32_t c = 0; c < SMP_MAX_CPUS; c++) {
        uint32_t expected = 0;
        if (__atomic_compare_exchange_n(&cpu_apic[c], &expected, id + 1U, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {
            __atomic_store_n(&apic_cpu[id], (uint8_t)(c + 1U), __ATOMIC_RELEASE);
            return 1;
        }
    }
    return 0;
}

/* AP musi wywolac sched_register_this_cpu() ZANIM uzyje czegokolwiek ze schedulera.
 * CPUID jest wolne (zwlaszcza w VM) - docelowo zastap je GS/per-CPU. */
uint32_t cpu_id(void) {
    if (smp_cpu_count <= 1U) return 0;
    uint32_t v = __atomic_load_n(&apic_cpu[apic_id_raw()], __ATOMIC_ACQUIRE);
    return v ? v - 1U : 0U;
}

/* ------------------------------------------------------------------------- */
/* Przerwania i blokady                                                      */
/* ------------------------------------------------------------------------- */

static inline uint32_t irq_save(void) {
    uint32_t f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) :: "memory");
    return f;
}

static inline void irq_restore(uint32_t f) {
    if (f & 0x200U) __asm__ volatile("sti" ::: "memory");
}

static inline void tlock_lock(tlock_t *l) {
    uint16_t me = __atomic_fetch_add(&l->t.next, 1, __ATOMIC_ACQUIRE);
    while (__atomic_load_n(&l->t.owner, __ATOMIC_ACQUIRE) != me) __builtin_ia32_pause();
}

static inline int tlock_trylock(tlock_t *l) {
    uint32_t old = __atomic_load_n(&l->all, __ATOMIC_RELAXED);
    if ((old & 0xFFFFU) != (old >> 16)) return 0;
    uint32_t nw = (old & 0xFFFF0000U) | ((old + 1U) & 0xFFFFU);
    return __atomic_compare_exchange_n(&l->all, &old, nw, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static inline void tlock_unlock(tlock_t *l) {
    __atomic_store_n(&l->t.owner, (uint16_t)(l->t.owner + 1U), __ATOMIC_RELEASE);
}

static inline uint32_t tlock_irqsave(tlock_t *l) {
    uint32_t f = irq_save();
    tlock_lock(l);
    return f;
}

static inline void tlock_irqrestore(tlock_t *l, uint32_t f) {
    tlock_unlock(l);
    irq_restore(f);
}

/* ------------------------------------------------------------------------- */
/* Pomocnicze                                                                */
/* ------------------------------------------------------------------------- */

static inline int prio_clamp(int p) {
    if (p < 0) return 0;
    if (p >= (int)NR_PRIORITIES) return (int)NR_PRIORITIES - 1;
    return p;
}

static inline struct proces_ext *ext_of(struct proces *p) {
    return &proc_ext[p - process_table];
}

static inline int state_is(struct proces *p, decltype(p->state) s) {
    decltype(p->state) v;
    __atomic_load(&p->state, &v, __ATOMIC_SEQ_CST);
    return v == s;
}

static inline void state_set(struct proces *p, decltype(p->state) s) {
    __atomic_store(&p->state, &s, __ATOMIC_SEQ_CST);
}

/* Zmiana stanu tylko, jesli nikt inny nie zmienil go w miedzyczasie (np. nie zabil zadania). */
static inline int state_cas(struct proces *p, decltype(p->state) from, decltype(p->state) to) {
    return __atomic_compare_exchange(&p->state, &from, &to, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

static inline int is_idle_task(struct proces *p) {
    for (uint32_t c = 0; c < SMP_MAX_CPUS; c++) {
        if (idle_task[c] == p) return 1;
    }
    return 0;
}

static inline uint32_t ncpus(void) {
    return smp_cpu_count < SMP_MAX_CPUS ? smp_cpu_count : SMP_MAX_CPUS;
}

static inline uint32_t mask_cpus(void) {
    uint32_t n = ncpus();
    return n >= 32U ? 0xFFFFFFFFU : ((1U << n) - 1U);
}

static inline uint32_t parked_mask(void) {
    return __atomic_load_n(&cpu_parked_mask, __ATOMIC_ACQUIRE);
}

static inline uint32_t usable_mask(void) {
    uint32_t m = cpu_online_mask & ~parked_mask() & mask_cpus();
    return m ? m : 1U;
}

static inline uint32_t cap_of(uint32_t c) {
    return cpu_meta[c].capacity ? cpu_meta[c].capacity : SCHED_CAP_PERF;
}

static inline uint32_t epu_of(uint32_t c) {
    return cpu_meta[c].epu ? cpu_meta[c].epu : SCHED_EPU_PERF;
}

static inline int cpu_is_idle(uint32_t c) {
    return idle_task[c] && current_cpu[c] == idle_task[c] && !cpu_rq[c].nr_running;
}

static inline int smt_sibling_busy(uint32_t c) {
    for (uint32_t m = __atomic_load_n(&cpu_meta[c].smt_mask, __ATOMIC_RELAXED); m; m &= m - 1U) {
        if (!cpu_is_idle((uint32_t)__builtin_ctz(m))) return 1;
    }
    return 0;
}

static inline int task_wants_perf(struct proces *p) {
    return p->sched_class == SCHED_REALTIME || p->sched_class == SCHED_CRITICAL || p->sched_class == SCHED_INTERACTIVE;
}

static inline int task_wants_eff(struct proces *p) {
    if (p->sched_class == SCHED_IDLE || p->sched_class == SCHED_BACKGROUND) return 1;
    if (p->sched_class == SCHED_NORMAL && ext_of(p)->util < SCHED_EFF_TASK_UTIL) return 1;
    return 0;
}

/* Rdzen o maksymalnej pojemnosci "pasuje" zawsze - inaczej zadania z util > 80%
 * nigdy nie zostalyby uznane za pasujace do zadnego CPU i migracja by sie zapetlala. */
static inline int fits_cpu(struct proces *p, uint32_t c) {
    uint32_t cap = cap_of(c);
    if (cap >= max_cap) return 1;
    return ext_of(p)->util * 1280U <= cap * 1024U;
}

static void sched_update_maxcap(void) {
    uint32_t m = 0;
    for (uint32_t c = 0; c < ncpus(); c++) {
        uint32_t cap = cap_of(c);
        if (cap > m) m = cap;
    }
    max_cap = m ? m : SCHED_CAP_PERF;
}

/* Obciazenie CPU w jednostkach wagi (util + minimalna waga na zadanie). */
static uint32_t cpu_weight(uint32_t c) {
    struct runqueue *rq = &cpu_rq[c];
    uint32_t w = rq->util_sum + rq->nr_running * SCHED_MIN_WEIGHT;
    struct proces *cur = current_cpu[c];
    if (cur && cur != idle_task[c] && cur->state == PROCES_RUNNING) {
        w += ext_of(cur)->util + SCHED_MIN_WEIGHT;
    }
    return w;
}

/* w * 1024 / pojemnosc, ale mnozeniem przez odwrotnosc (bez drogiego div w goracej sciezce). */
static inline uint32_t weight_to_load(uint32_t w, uint32_t c) {
    uint32_t inv = cpu_meta[c].inv_cap ? cpu_meta[c].inv_cap : ((1U << 20) / SCHED_CAP_PERF);
    if (w > (1U << 21)) w = 1U << 21;
    return (uint32_t)(((uint64_t)w * inv) >> 10);
}

static inline uint32_t cpu_load_norm(uint32_t c) {
    return weight_to_load(cpu_weight(c), c);
}

/* ------------------------------------------------------------------------- */
/* Kolejka gotowych (priorytety + lista wg vruntime)                         */
/* ------------------------------------------------------------------------- */

static inline void prio_bitmap_set(struct runqueue *rq, int prio) {
    rq->prio_bitmap[prio >> 5] |= (1U << (prio & 31));
}

static inline void prio_bitmap_clear(struct runqueue *rq, int prio) {
    rq->prio_bitmap[prio >> 5] &= ~(1U << (prio & 31));
}

static inline int prio_find_highest(struct runqueue *rq) {
    for (int i = 0; i < (int)PRIO_WORDS; i++) {
        if (rq->prio_bitmap[i]) return i * 32 + __builtin_ctz(rq->prio_bitmap[i]);
    }
    return -1;
}

/* Wersja bez blokady (do szybkich sciezek): wynik moze byc o tick nieaktualny, co jest bezpieczne. */
static inline int prio_peek_highest(struct runqueue *rq) {
    for (int i = 0; i < (int)PRIO_WORDS; i++) {
        uint32_t b = __atomic_load_n(&rq->prio_bitmap[i], __ATOMIC_RELAXED);
        if (b) return i * 32 + __builtin_ctz(b);
    }
    return -1;
}

static inline int vruntime_managed(struct proces *p) {
    return p->sched_class != SCHED_REALTIME && p->sched_class != SCHED_CRITICAL && p->sched_class != SCHED_IDLE;
}

static inline void rq_update_min_vruntime(struct runqueue *rq, struct proces *a, struct proces *b) {
    uint64_t v = ~0ULL;
    if (a && vruntime_managed(a) && a->vruntime < v) v = a->vruntime;
    if (b && vruntime_managed(b) && b->vruntime < v) v = b->vruntime;
    if (v != ~0ULL && v > rq->min_vruntime) rq->min_vruntime = v;
}

/* Wolajacy trzyma blokade cpu_rq[cpu]. */
static void runq_enqueue_locked(struct proces *p, uint32_t cpu) {
    struct proces_ext *e = ext_of(p);
    if (cpu >= SMP_MAX_CPUS) cpu = 0;

    /* Atomowe zajecie: dwa CPU z roznymi blokadami nie wstawia zadania do dwoch kolejek. */
    uint32_t expected = NO_CPU;
    if (!__atomic_compare_exchange_n(&e->rq_cpu, &expected, cpu, 0, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) return;
    /* Zabite / zablokowane zadanie i atrapa okna (bez stosu) nie moga trafic do kolejki.
     * Kolejnosc rq_cpu -> state jest parowana z state -> rq_cpu w proces_kill. */
    if (!p->kernel_stack || !state_is(p, PROCES_READY)) {
        __atomic_store_n(&e->rq_cpu, NO_CPU, __ATOMIC_SEQ_CST);
        return;
    }

    struct runqueue *rq = &cpu_rq[cpu];
    int prio = prio_clamp(p->priority);

    if (vruntime_managed(p)) {
        uint64_t mv = rq->min_vruntime;
        uint64_t lo = mv > SCHED_VRUNTIME_CREDIT ? mv - SCHED_VRUNTIME_CREDIT : 0ULL;
        uint64_t hi = mv + SCHED_VRUNTIME_MAXLAG;
        if (p->vruntime < lo) p->vruntime = lo;
        else if (p->vruntime > hi) p->vruntime = hi;
    }

    struct proces *after = rq->prio_tail[prio];
    if (p->sched_class != SCHED_REALTIME && p->sched_class != SCHED_CRITICAL) {
        while (after && after->vruntime > p->vruntime) after = after->run_prev;
    }
    p->run_prev = after;
    p->run_next = after ? after->run_next : rq->prio_head[prio];
    if (after) after->run_next = p; else rq->prio_head[prio] = p;
    if (p->run_next) p->run_next->run_prev = p; else rq->prio_tail[prio] = p;

    prio_bitmap_set(rq, prio);
    rq->nr_running++;
    __atomic_fetch_or(&rq_busy_mask, 1U << cpu, __ATOMIC_RELAXED);

    e->qprio = prio;
    e->qutil = e->util;
    e->qperf = (task_wants_perf(p) && e->util >= SCHED_PERF_DEMAND_UTIL) ? 1U : 0U;
    rq->util_sum += e->qutil;
    rq->nr_perf += e->qperf;
}

static void runq_dequeue_locked(struct proces *p, struct runqueue *rq) {
    struct proces_ext *e = ext_of(p);
    int prio = e->qprio;                       /* priorytet z chwili wstawienia, odporny na zmiany */
    if (p->run_prev) p->run_prev->run_next = p->run_next;
    else rq->prio_head[prio] = p->run_next;
    if (p->run_next) p->run_next->run_prev = p->run_prev;
    else rq->prio_tail[prio] = p->run_prev;
    p->run_next = 0;
    p->run_prev = 0;
    if (!rq->prio_head[prio]) prio_bitmap_clear(rq, prio);
    if (rq->nr_running > 0) rq->nr_running--;
    if (!rq->nr_running) __atomic_fetch_and(&rq_busy_mask, ~(1U << (uint32_t)(rq - cpu_rq)), __ATOMIC_RELAXED);
    rq->util_sum = rq->util_sum >= e->qutil ? rq->util_sum - e->qutil : 0;
    rq->nr_perf = rq->nr_perf >= e->qperf ? rq->nr_perf - e->qperf : 0;
    __atomic_store_n(&e->rq_cpu, NO_CPU, __ATOMIC_SEQ_CST);
}

/* Zdejmuje najlepsze zadanie o priorytecie <= limit, pomijajac te, ktore sa
 * jeszcze w trakcie przelaczania na innym CPU (on_cpu). */
static struct proces *rq_pop_best_locked(struct runqueue *rq, int limit) {
    for (int w = 0; w < (int)PRIO_WORDS; w++) {
        uint32_t bits = rq->prio_bitmap[w];
        while (bits) {
            int prio = w * 32 + __builtin_ctz(bits);
            if (prio > limit) return 0;
            bits &= bits - 1U;
            for (struct proces *p = rq->prio_head[prio]; p; p = p->run_next) {
                if (!__atomic_load_n(&ext_of(p)->on_cpu, __ATOMIC_ACQUIRE)) {
                    runq_dequeue_locked(p, rq);
                    return p;
                }
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Kolejki oczekiwania i uspienia                                            */
/* ------------------------------------------------------------------------- */

static void waitq_enqueue_locked(struct proces *p) {
    p->wait_next = 0;
    p->wait_prev = wait_tail;
    if (wait_tail) wait_tail->wait_next = p;
    else wait_head = p;
    wait_tail = p;
}

static void waitq_dequeue_locked(struct proces *p) {
    if (p->wait_prev) p->wait_prev->wait_next = p->wait_next;
    else wait_head = p->wait_next;
    if (p->wait_next) p->wait_next->wait_prev = p->wait_prev;
    else wait_tail = p->wait_prev;
    p->wait_next = 0;
    p->wait_prev = 0;
}

static void sleep_insert_locked(struct proces *p) {
    struct proces *after = sleep_tail;
    while (after && after->sleep_until > p->sleep_until) after = after->wait_prev;
    p->wait_prev = after;
    p->wait_next = after ? after->wait_next : sleep_head;
    if (after) after->wait_next = p; else sleep_head = p;
    if (p->wait_next) p->wait_next->wait_prev = p; else sleep_tail = p;
}

static void sleep_remove_locked(struct proces *p) {
    if (p->wait_prev) p->wait_prev->wait_next = p->wait_next;
    else sleep_head = p->wait_next;
    if (p->wait_next) p->wait_next->wait_prev = p->wait_prev;
    else sleep_tail = p->wait_prev;
    p->wait_next = 0;
    p->wait_prev = 0;
}

static inline void wait_remove_any_locked(struct proces *p) {
    if (p->state == PROCES_SLEEPING) sleep_remove_locked(p);
    else waitq_dequeue_locked(p);
}

static struct proces *sched_pick_next_locked(uint32_t cpu) {
    return rq_pop_best_locked(&cpu_rq[cpu], (int)NR_PRIORITIES - 1);
}

/* ------------------------------------------------------------------------- */
/* Utylizacja zadan                                                          */
/* ------------------------------------------------------------------------- */

/* Zanik geometryczny o polokresie 32 tickow: y^32 = 0.5, wartosci * 1024. */
static const uint16_t util_y32[32] = {
    1024, 1002, 981, 960, 939, 919, 899, 880, 861, 843, 825, 807, 790, 773, 756, 740,
    724, 709, 694, 679, 664, 650, 636, 622, 609, 596, 583, 570, 558, 546, 534, 523
};

/* O(1) zamiast petli do 192 iteracji w przerwaniu. */
static void util_decay(struct proces *p) {
    struct proces_ext *e = ext_of(p);
    uint64_t now = global_ticks;
    uint64_t dt = now > e->util_stamp ? now - e->util_stamp : 0;
    uint32_t v = e->util;
    if (dt >= 352ULL) {
        v = 0;
    } else if (dt) {
        uint32_t n = (uint32_t)dt;
        v = ((v >> (n >> 5)) * (uint32_t)util_y32[n & 31U]) >> 10;
    }
    e->util = v < 16U ? 0U : v;
    e->util_stamp = now;
}

/* ------------------------------------------------------------------------- */
/* Wybor CPU (energy / capacity aware)                                       */
/* ------------------------------------------------------------------------- */

/* Dwa tryby:
 *  - EAS (zaden CPU nie jest przeciazony): wygrywa rdzen o najnizszym koszcie ENERGII
 *    (E-core dla malych zadan, P-core dla duzych), lekki skladnik obciazenia rozprasza zadania
 *    w obrebie tego samego typu rdzeni.
 *  - przeciazenie (cpu_over_mask != 0): klasyczne rownowazenie obciazenia znormalizowanego
 *    do pojemnosci, zeby nie trzymac pracy na oszczednych rdzeniach kosztem przepustowosci. */
static uint32_t select_cpu_excl(struct proces *p, uint32_t excl) {
    struct proces_ext *e = ext_of(p);
    uint32_t online = cpu_online_mask & mask_cpus();
    uint32_t allowed = e->affinity & online & ~excl;
    if (!allowed) allowed = e->affinity & online;
    if (!allowed) allowed = usable_mask();

    uint32_t parked = parked_mask();
    int want_perf = task_wants_perf(p);
    int want_eff = !want_perf && task_wants_eff(p);
    int eas = !want_perf && !__atomic_load_n(&cpu_over_mask, __ATOMIC_RELAXED);

    uint32_t prev = p->cpu;
    if (prev < SMP_MAX_CPUS && ((allowed >> prev) & 1U) && !((parked >> prev) & 1U) &&
        cpu_is_idle(prev) && fits_cpu(p, prev) && !smt_sibling_busy(prev)) {
        int prev_eff = cpu_meta[prev].type == SCHED_CPU_EFF;
        int ok = want_perf ? !prev_eff : (want_eff ? prev_eff : (!prev_eff || !eas));
        if (ok) return prev;
    }

    uint32_t tw = e->util + SCHED_MIN_WEIGHT;
    uint64_t now = global_ticks;
    uint32_t best_cpu = (uint32_t)__builtin_ctz(allowed);
    uint32_t best_cost = 0xFFFFFFFFU;

    for (uint32_t m = allowed; m; m &= m - 1U) {
        uint32_t c = (uint32_t)__builtin_ctz(m);
        uint32_t cap = cap_of(c);
        uint32_t w = cpu_weight(c) + tw;
        uint32_t load = weight_to_load(w, c);     /* obciazenie CPU PO dolozeniu tego zadania */
        int is_eff = cpu_meta[c].type == SCHED_CPU_EFF;
        uint32_t cost;

        if (eas) {
            cost = (tw * epu_of(c)) >> 10;
            cost += load >> 3;
            if (is_eff && !want_eff) cost += SCHED_EFF_LEAN_PENALTY;
            if ((uint64_t)w * 1280U > (uint64_t)cap * 1024U) cost += SCHED_OVERCOMMIT_COST;
        } else {
            cost = load;
            if (!is_eff) {
                if (want_eff) cost += 384U;
                else if (!want_perf) cost += 48U;
            }
        }

        if (!fits_cpu(p, c)) cost += 1000000U;
        if (want_perf && is_eff) cost += 500000U;
        if (parked & (1U << c)) cost += SCHED_WAKE_PARKED_COST;
        if (smt_sibling_busy(c)) cost += SCHED_SMT_PENALTY;
        if (cpu_is_idle(c)) cost = cost > SCHED_IDLE_BONUS ? cost - SCHED_IDLE_BONUS : 0U;
        if (c == p->cpu) {
            uint32_t b = (now - p->exec_start) <= SCHED_CACHE_HOT_TICKS ? SCHED_CACHE_BONUS_HOT : SCHED_CACHE_BONUS_COLD;
            cost = cost > b ? cost - b : 0U;
        }
        if (cost < best_cost) {
            best_cost = cost;
            best_cpu = c;
        }
    }
    if (parked & (1U << best_cpu)) {
        __atomic_fetch_and(&cpu_parked_mask, ~(1U << best_cpu), __ATOMIC_SEQ_CST);
    }
    return best_cpu;
}

static inline uint32_t select_cpu(struct proces *p) {
    return select_cpu_excl(p, 0);
}

/* ------------------------------------------------------------------------- */
/* Balansowanie                                                              */
/* ------------------------------------------------------------------------- */

static int pullable(struct proces *p, uint32_t victim, uint32_t dest, int misfit_only) {
    struct proces_ext *e = ext_of(p);
    if (__atomic_load_n(&e->on_cpu, __ATOMIC_ACQUIRE)) return 0;
    if (!((e->affinity >> dest) & 1U)) return 0;
    if (misfit_only) return !fits_cpu(p, victim) && fits_cpu(p, dest);
    if (!fits_cpu(p, dest) && fits_cpu(p, victim)) return 0;
    if (task_wants_perf(p) && cpu_meta[dest].type != SCHED_CPU_PERF) return 0;
    if (cpu_meta[dest].type == SCHED_CPU_PERF && cpu_meta[victim].type == SCHED_CPU_EFF && task_wants_eff(p)) return 0;
    return 1;
}

/* Wolane z wylaczonymi przerwaniami (tick / schedule_cpu). */
static struct proces *pull_from(uint32_t victim, uint32_t dest, int misfit_only) {
    struct runqueue *v = &cpu_rq[victim];
    if (!v->nr_running) return 0;
    if (!tlock_trylock(&v->lock)) return 0;

    struct proces *found = 0;
    uint32_t scanned = 0;
    for (int w = 0; w < (int)PRIO_WORDS && !found && scanned < SCHED_PULL_SCAN_LIMIT; w++) {
        uint32_t bits = v->prio_bitmap[w];
        while (bits && !found && scanned < SCHED_PULL_SCAN_LIMIT) {
            int b = __builtin_ctz(bits);
            bits &= bits - 1U;
            struct proces *p = v->prio_head[w * 32 + b];
            while (p && scanned < SCHED_PULL_SCAN_LIMIT) {
                scanned++;
                if (pullable(p, victim, dest, misfit_only)) {
                    found = p;
                    break;
                }
                p = p->run_next;
            }
        }
    }
    if (found) runq_dequeue_locked(found, v);
    tlock_unlock(&v->lock);
    if (found) {
        found->cpu = dest;
        found->nr_migrations++;
    }
    return found;
}

static struct proces *balance_pull(uint32_t cpu) {
    uint32_t usable = usable_mask();
    if (!((usable >> cpu) & 1U)) return 0;

    /* Szybka sciezka O(1): jesli zadna inna kolejka nie ma zadan, nie ma czego ciagnac.
     * Bezczynne rdzenie nie skanuja juz wszystkich CPU co tick. */
    uint32_t busy = __atomic_load_n(&rq_busy_mask, __ATOMIC_RELAXED) & usable & ~(1U << cpu);
    if (!busy) return 0;

    /* 1) rdzen wydajny sciaga zadania "misfit" z rdzeni energooszczednych */
    if (cpu_meta[cpu].type == SCHED_CPU_PERF) {
        for (uint32_t m = busy; m; m &= m - 1U) {
            uint32_t i = (uint32_t)__builtin_ctz(m);
            if (cpu_meta[i].type != SCHED_CPU_EFF) continue;
            struct proces *t = pull_from(i, cpu, 1);
            if (t) return t;
        }
    }

    /* 2) klasyczne wyrownanie obciazenia znormalizowanego do pojemnosci */
    int idle_now = cpu_is_idle(cpu);
    uint32_t mine = cpu_load_norm(cpu);
    uint32_t best = idle_now ? mine : mine + SCHED_IMBALANCE_MARGIN;
    if (idle_now && smt_sibling_busy(cpu)) best += SCHED_SMT_PENALTY;
    uint32_t victim = cpu;
    for (uint32_t m = busy; m; m &= m - 1U) {
        uint32_t i = (uint32_t)__builtin_ctz(m);
        uint32_t l = cpu_load_norm(i);
        if (l > best) {
            best = l;
            victim = i;
        }
    }
    if (victim == cpu) return 0;
    return pull_from(victim, cpu, 0);
}

/* Aktywna migracja zadania biezacego: "misfit" w gore, male zadania w dol na E-core.
 * Sama migracja odbywa sie w schedule_cpu (zadanie nie siedzi w kolejce, wiec nie da sie go pociagnac). */
static void misfit_check(uint32_t cpu, struct proces *cur) {
    struct proces_ext *e = ext_of(cur);
    if (e->migrate_to != NO_CPU) return;
    uint32_t cand = e->affinity & cpu_online_mask & mask_cpus() & ~(1U << cpu);
    if (!cand) return;

    int up = !fits_cpu(cur, cpu);
    int down = cpu_meta[cpu].type == SCHED_CPU_PERF && !task_wants_perf(cur) &&
               task_wants_eff(cur) && e->util < SCHED_DOWNMIGRATE_UTIL;
    if (!up && !down) return;

    uint32_t target = NO_CPU;
    uint32_t target_cap = 0;
    for (uint32_t m = cand; m; m &= m - 1U) {
        uint32_t c = (uint32_t)__builtin_ctz(m);
        if (!cpu_is_idle(c)) continue;
        uint32_t cap = cap_of(c);
        if (up) {
            if (cap <= cap_of(cpu)) continue;
            if (cap > target_cap || (cap == target_cap && target != NO_CPU &&
                                     smt_sibling_busy(target) && !smt_sibling_busy(c))) {
                target = c;
                target_cap = cap;
            }
        } else {
            if (cpu_meta[c].type != SCHED_CPU_EFF) continue;
            target = c;
            break;
        }
    }
    if (target == NO_CPU) return;
    if (parked_mask() & (1U << target)) {
        __atomic_fetch_and(&cpu_parked_mask, ~(1U << target), __ATOMIC_SEQ_CST);
    }
    e->migrate_to = target;
}

/* ------------------------------------------------------------------------- */
/* Zarzadzanie energia (parkowanie rdzeni)                                   */
/* ------------------------------------------------------------------------- */

static void drain_cpu(uint32_t c) {
    struct runqueue *rq = &cpu_rq[c];
    uint32_t n = rq->nr_running;
    while (n--) {
        uint32_t f = tlock_irqsave(&rq->lock);
        struct proces *p = rq_pop_best_locked(rq, (int)NR_PRIORITIES - 1);
        tlock_irqrestore(&rq->lock, f);
        if (!p) break;
        p->cpu = select_cpu_excl(p, 1U << c);   /* nie wybieraj z powrotem parkowanego rdzenia bo ci krowa nasika! */
        p->nr_migrations++;
        sched_enqueue(p);
    }
}

/* O(liczba CPU) zamiast przegladania calej process_table. */
static void energy_manage(void) {
    uint32_t n = ncpus();
    uint32_t total = 0;
    int perf_demand = 0;
    for (uint32_t c = 0; c < n; c++) {
        struct runqueue *rq = &cpu_rq[c];
        total += rq->util_sum;
        if (rq->nr_perf) perf_demand = 1;
        struct proces *cur = current_cpu[c];
        if (cur && cur != idle_task[c] && cur->state == PROCES_RUNNING) {
            uint32_t u = ext_of(cur)->util;
            total += u;
            if (task_wants_perf(cur) && u >= SCHED_PERF_DEMAND_UTIL) perf_demand = 1;
        }
    }

    uint32_t need = total + (total >> 2);
    uint32_t online = cpu_online_mask & mask_cpus();
    uint32_t desired = 1U;
    uint32_t cap = cap_of(0);

    for (uint32_t pass = 0; pass < 2 && cap < need; pass++) {
        uint32_t want_type = pass == 0 ? SCHED_CPU_EFF : SCHED_CPU_PERF;
        for (uint32_t c = 1; c < n && cap < need; c++) {
            if (!((online >> c) & 1U) || ((desired >> c) & 1U)) continue;
            if (cpu_meta[c].type != want_type) continue;
            if (pass == 1 && (cpu_meta[c].smt_mask & desired)) continue;
            desired |= (1U << c);
            cap += cap_of(c);
        }
        if (pass == 1 && cap < need) {
            for (uint32_t c = 1; c < n && cap < need; c++) {
                if (!((online >> c) & 1U) || ((desired >> c) & 1U)) continue;
                if (cpu_meta[c].type != SCHED_CPU_PERF) continue;
                desired |= (1U << c);
                cap += cap_of(c);
            }
        }
    }

    if (perf_demand) {
        int have_perf = 0;
        for (uint32_t c = 0; c < n; c++) {
            if (((desired >> c) & 1U) && cpu_meta[c].type == SCHED_CPU_PERF) have_perf = 1;
        }
        if (!have_perf) {
            for (uint32_t c = 1; c < n; c++) {
                if (((online >> c) & 1U) && cpu_meta[c].type == SCHED_CPU_PERF) {
                    desired |= (1U << c);
                    break;
                }
            }
        }
    }

    uint32_t parked = parked_mask();
    for (uint32_t c = 1; c < n; c++) {
        uint32_t bit = 1U << c;
        if (!(online & bit)) continue;
        if (desired & bit) {
            if (parked & bit) __atomic_fetch_and(&cpu_parked_mask, ~bit, __ATOMIC_SEQ_CST);
        } else if (!(parked & bit) && cpu_meta[c].idle_ticks >= SCHED_PARK_IDLE_TICKS &&
                   !cpu_rq[c].nr_running && cpu_is_idle(c)) {
            __atomic_fetch_or(&cpu_parked_mask, bit, __ATOMIC_SEQ_CST);
            drain_cpu(c);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Topologia CPU                                                             */
/* ------------------------------------------------------------------------- */

/* Jedno miejsce ustawiajace metadane rdzenia (typ, pojemnosc, odwrotnosc, koszt energii). */
static void cpu_apply_meta(uint32_t cpu, uint32_t type, uint32_t cap) {
    if (!cap) cap = SCHED_CAP_PERF;
    if (cap > (1U << 20)) cap = 1U << 20;
    cpu_meta[cpu].type = type;
    cpu_meta[cpu].capacity = cap;
    cpu_meta[cpu].inv_cap = (1U << 20) / cap;
    cpu_meta[cpu].epu = type == SCHED_CPU_EFF ? SCHED_EPU_EFF : SCHED_EPU_PERF;
    sched_update_maxcap();
}

static void cpu_apply_core(uint32_t cpu, uint32_t core) {
    uint32_t tag = core + 1U;
    uint32_t sib = 0;
    __atomic_store_n(&cpu_meta[cpu].core_tag, tag, __ATOMIC_SEQ_CST);
    for (uint32_t c = 0; c < SMP_MAX_CPUS; c++) {
        if (c == cpu || __atomic_load_n(&cpu_meta[c].core_tag, __ATOMIC_SEQ_CST) != tag) continue;
        sib |= 1U << c;
        __atomic_fetch_or(&cpu_meta[c].smt_mask, 1U << cpu, __ATOMIC_RELAXED);
    }
    __atomic_fetch_or(&cpu_meta[cpu].smt_mask, sib, __ATOMIC_RELAXED);
}

/* Pozwala kodowi platformy (ACPI/CPPC/kalibracja) nadpisac typ i pojemnosc rdzenia. */
void cpu_set_topology(uint32_t cpu, uint32_t type, uint32_t capacity) {
    if (cpu >= SMP_MAX_CPUS) return;
    cpu_apply_meta(cpu, type, capacity);
}

void cpu_set_core(uint32_t cpu, uint32_t core) {
    if (cpu >= SMP_MAX_CPUS) return;
    cpu_apply_core(cpu, core);
}

/* Nadpisanie kosztu energii na jednostke pracy (1024 = P-core), np. z kalibracji lub tablic EM. */
void cpu_set_energy(uint32_t cpu, uint32_t epu) {
    if (cpu >= SMP_MAX_CPUS || !epu) return;
    cpu_meta[cpu].epu = epu;
}

void sched_register_this_cpu(void) {
    if (!sched_bind_this_cpu()) return;        /* wiecej rdzeni niz SMP_MAX_CPUS */
    uint32_t cpu = (uint32_t)apic_cpu[apic_id_raw()] - 1U;
    uint32_t a, b, c, d;
    uint32_t type = SCHED_CPU_PERF;
    uint32_t cap = SCHED_CAP_PERF;
    uint32_t core = cpu;
    cpuid_raw(0, 0, &a, &b, &c, &d);
    uint32_t maxleaf = a;
    if (maxleaf >= 7U) {
        cpuid_raw(7, 0, &a, &b, &c, &d);
        if (((d >> 15) & 1U) && maxleaf >= 0x1AU) {
            cpuid_raw(0x1A, 0, &a, &b, &c, &d);
            if ((a >> 24) == 0x20U) {
                type = SCHED_CPU_EFF;
                cap = SCHED_CAP_EFF;
            }
        }
    }
    if (maxleaf >= 0xBU) {
        cpuid_raw(0xB, 0, &a, &b, &c, &d);
        if ((((c >> 8) & 0xFFU) == 1U) && (b & 0xFFFFU)) core = d >> (a & 0x1FU);
    }
    cpu_apply_meta(cpu, type, cap);
    cpu_apply_core(cpu, core);
    /* AP zarejestrowany po proces_init() dostaje tu swoje zadanie idle. */
    if (kernel_page_dir_phys) sched_init_cpu_idle(cpu);
}

uint32_t sched_cpu_util(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) return 0;
    return cpu_meta[cpu].util;
}

uint32_t sched_cpu_capacity(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) return 0;
    return cap_of(cpu);
}

uint32_t sched_cpu_type(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) return SCHED_CPU_PERF;
    return cpu_meta[cpu].type;
}

int sched_cpu_parked(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) return 0;
    return (parked_mask() >> cpu) & 1U;
}

uint32_t sched_idle_hint(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) return 0;
    if ((parked_mask() >> cpu) & 1U) return 2U;
    if (cpu_meta[cpu].idle_ticks >= 32U) return 1U;
    return 0U;
}

/* ------------------------------------------------------------------------- */
/* Stos procesu uzytkownika                                                  */
/* ------------------------------------------------------------------------- */

void proces_ustaw_stos(struct proces *p, uint32_t entry_point, uint32_t arg) {
    p->user_stack = USER_STACK_TOP;
    uint32_t slot = (uint32_t)(p - process_table);
    if (slot >= MAX_PROCESSES) return;
    p->kernel_stack = (uint32_t)&user_kernel_stacks[slot][SCHED_STACK_WORDS];

    /* timer_entry restores this same register and iret frame after a switch. */
    uint32_t *stack = (uint32_t *)p->kernel_stack;
    *--stack = GDT_SEL_RING3_DATA; /* user SS */
    *--stack = p->user_stack;      /* user ESP */
    *--stack = 0x202;              /* user EFLAGS */
    *--stack = GDT_SEL_RING3_CODE; /* user CS */
    *--stack = entry_point;        /* user EIP */
    *--stack = arg;                /* eax */
    *--stack = 0;                  /* ebx */
    *--stack = 0;                  /* ecx */
    *--stack = 0;                  /* edx */
    *--stack = 0;                  /* esi */
    *--stack = 0;                  /* edi */
    *--stack = 0;                  /* ebp */
    *--stack = GDT_SEL_RING3_DATA; /* ds */
    *--stack = GDT_SEL_RING3_DATA; /* es */
    *--stack = GDT_SEL_RING3_DATA; /* fs */
    *--stack = GDT_SEL_RING3_DATA; /* gs */

    p->regs.esp = (uint32_t)stack;
    p->regs.ebp = (uint32_t)stack;
    p->regs.eax = arg;
    p->regs.ebx = 0;
    p->regs.ecx = 0;
    p->regs.edx = 0;
    p->regs.esi = 0;
    p->regs.edi = 0;
    p->regs.eflags = 0x202;
    p->regs.cs = GDT_SEL_RING3_CODE;
    p->regs.ds = GDT_SEL_RING3_DATA;
    p->regs.es = GDT_SEL_RING3_DATA;
    p->regs.fs = GDT_SEL_RING3_DATA;
    p->regs.gs = GDT_SEL_RING3_DATA;
    p->regs.ss = GDT_SEL_RING3_DATA;
    p->regs.eip = entry_point;
}

static void proces_kernel_task_exit(void) {
    struct proces *cur = proces_aktualny();
    if (cur && cur->pid) {
        proces_zakoncz(cur->pid);
    }
    for (;;) {
        proces_yield();
    }
}

static void proces_ustaw_stos_jadra(struct proces *p, uint32_t entry_point, uint32_t arg) {
    uint32_t *stack = (uint32_t *)p->kernel_stack;
    *--stack = (uint32_t)proces_kernel_task_exit;
    *--stack = 0x202U;
    *--stack = GDT_RING0_CODE;
    *--stack = entry_point;
    *--stack = arg; /* eax */
    *--stack = 0; /* ebx */
    *--stack = 0; /* ecx */
    *--stack = 0; /* edx */
    *--stack = 0; /* esi */
    *--stack = 0; /* edi */
    *--stack = 0; /* ebp */
    *--stack = GDT_RING0_DATA; /* ds */
    *--stack = GDT_RING0_DATA; /* es */
    *--stack = GDT_RING0_DATA; /* fs */
    *--stack = GDT_RING0_DATA; /* gs */
    p->regs.esp = (uint32_t)stack;
    p->regs.ebp = 0;
    p->regs.eax = arg;
    p->regs.ebx = p->regs.ecx = p->regs.edx = 0;
    p->regs.esi = p->regs.edi = 0;
    p->regs.eflags = 0x202U;
    p->regs.cs = GDT_RING0_CODE;
    p->regs.ds = p->regs.es = p->regs.fs = p->regs.gs = GDT_RING0_DATA;
    p->regs.ss = GDT_RING0_DATA;
    p->regs.eip = entry_point;
}

static void proces_idle_loop(void) {
    for (;;) __asm__ volatile("sti; hlt" ::: "memory");
}

static uint32_t time_slice_for(struct proces *p) {
    if (p->sched_class == SCHED_REALTIME || p->sched_class == SCHED_CRITICAL) return 2U;
    if (p->sched_class == SCHED_IDLE) return 1U;
    if (p->sched_class == SCHED_INTERACTIVE) return 6U;
    if (p->sched_class == SCHED_BACKGROUND) return 8U;
    return DEFAULT_TIME_SLICE;
}

/* ------------------------------------------------------------------------- */
/* Rdzen schedulera                                                          */
/* ------------------------------------------------------------------------- */

static void proces_free_user_space(uint32_t *pd) {
    if (!pd || pd == (uint32_t *)kernel_page_dir_phys) return;
    uint32_t *fb_pt = (uint32_t *)(pd[0xFD000000 >> 22] & ~0xFFF);
    uint32_t first_pde = USER_MEM_START >> 22;
    uint32_t last_pde = (USER_MEM_END - 1U) >> 22;
    for (uint32_t pde = first_pde; pde <= last_pde; pde++) {
        if (!(pd[pde] & PAGE_PRESENT)) continue;
        uint32_t *pt = (uint32_t *)(pd[pde] & ~0xFFFU);
        for (uint32_t i = 0; i < 1024; i++) {
            if (pt[i] & PAGE_PRESENT) paging_free_frame((void *)(pt[i] & ~0xFFFU));
        }
        paging_free_frame(pt);
    }
    paging_free_frame(fb_pt);
    paging_free_frame(pd);
}

extern "C" void proces_bootstrap_bind(uint32_t *interrupt_frame) {
    uint32_t cpu = cpu_id();
    if (cpu >= SMP_MAX_CPUS || current_cpu[cpu] || !idle_task[cpu]) return;

    struct proces *bootstrap = idle_task[cpu];
    uint32_t *old_pd = bootstrap->page_directory;
    bootstrap->page_directory = (uint32_t *)kernel_page_dir_phys;
    if (old_pd && old_pd != bootstrap->page_directory) proces_free_user_space(old_pd);

    bootstrap->kernel_stack = gdt_kernel_stack_top();
    bootstrap->regs.esp = (uint32_t)interrupt_frame;
    ext_of(bootstrap)->on_cpu = 1U;
    state_set(bootstrap, PROCES_RUNNING);
    current_cpu[cpu] = bootstrap;
    current_process = bootstrap;
    gdt_tss()->esp0 = bootstrap->kernel_stack;
}

/* Zwalnia zadanie wylaczone z CPU w POPRZEDNIM przelaczeniu. Wolac:
 *  - na poczatku schedule_cpu (fallback), oraz
 *  - najlepiej zaraz po faktycznym przelaczeniu kontekstu (kod asm / powrot z IRQ),
 *    zeby inny CPU mogl od razu przejac zadanie.
 * NIGDY nie wolac, gdy CPU wciaz dziala na stosie poprzedniego zadania. */
void sched_finish_switch(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) return;
    struct proces *prev = last_prev_s[cpu].v;
    if (!prev) return;
    last_prev_s[cpu].v = 0;
    struct proces_ext *e = ext_of(prev);
    __atomic_store_n(&e->on_cpu, 0U, __ATOMIC_SEQ_CST);
    uint32_t *pd = __atomic_exchange_n(&e->reap_pd, (uint32_t *)0, __ATOMIC_SEQ_CST);
    if (pd) proces_free_user_space(pd);
}

/* Przejmuje zadanie zdjete z kolejki. Jesli inny CPU je w tym czasie zabil, zwraca 0.
 * Najpierw on_cpu, potem state - odwrotnie niz w proces_kill. */
static struct proces *sched_claim(struct proces *p) {
    if (!p) return 0;
    struct proces_ext *e = ext_of(p);
    __atomic_store_n(&e->on_cpu, 1U, __ATOMIC_SEQ_CST);
    if (state_cas(p, PROCES_READY, PROCES_RUNNING)) return p;
    __atomic_store_n(&e->on_cpu, 0U, __ATOMIC_SEQ_CST);
    uint32_t *pd = __atomic_exchange_n(&e->reap_pd, (uint32_t *)0, __ATOMIC_SEQ_CST);
    if (pd) proces_free_user_space(pd);
    return 0;
}

/* ---- diagnostyka: zatrzymaj sie ZANIM uszkodzony stos wywola wyjatek ---- */
static void sched_hex(const char *opis, uint32_t v) {
    char b[11] = "0x00000000";
    for (int i = 0; i < 8; i++) b[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15U];
    kprint(opis);
    kprint(b);
}

static void sched_blad_stosu(const char *powod, struct proces *p, const uint32_t *f) {
    __asm__ volatile("cli");
    kprint("\n[sched] ");
    kprint(powod);
    kprint(" zadanie=");
    kprint(p->name);
    sched_hex(" slot=", (uint32_t)(p - process_table));
    sched_hex(" stos=", (uint32_t)&user_kernel_stacks[p - process_table][0]);
    sched_hex(" esp=", p->regs.esp);
    sched_hex(" entry=", p->entry_point);
    if (f) {
        sched_hex(" eip=", f[11]);
        sched_hex(" cs=", f[12]);
        sched_hex(" eflags=", f[13]);
    }
    kprint("\n");
    for (;;) __asm__ volatile("hlt");
}

static void sched_sprawdz_stos(struct proces *p) {
    /* bootstrap (idle po proces_bootstrap_bind) dziala na stosie jadra, ale
     * magic w jego slocie pozostaje nietkniety, wiec test jest dla niego bezpieczny */
    if (user_kernel_stacks[p - process_table][0] != SCHED_STACK_MAGIC)
        sched_blad_stosu("PRZEPELNIONY STOS", p, 0);
}

/* Ramka: gs fs es ds ebp edi esi edx ecx ebx eax eip cs eflags */
static void sched_sprawdz_ramke(struct proces *p) {
    const uint32_t *f = (const uint32_t *)p->regs.esp;
    if ((uint32_t)f < 0x1000U) sched_blad_stosu("ZLY ESP", p, 0);
    uint32_t cs = f[12] & 0xFFFFU;
    if (f[11] < 0x100000U || (cs != GDT_RING0_CODE && cs != GDT_SEL_RING3_CODE))
        sched_blad_stosu("USZKODZONA RAMKA", p, f);
}

static void schedule_cpu(uint32_t cpu, int yield) {
    struct runqueue *rq = &cpu_rq[cpu];
    struct proces *cur = current_cpu[cpu];
    struct proces *idle = idle_task[cpu];

    sched_finish_switch(cpu);

    int cur_runnable = cur && state_is(cur, PROCES_RUNNING);
    int cur_is_idle = cur && cur == idle;
    int expired = yield || (cur_runnable && cur->time_slice == 0);

    /* Czy biezace zadanie ma opuscic ten CPU (zadanie migracji lub naruszone affinity)? */
    uint32_t mig = NO_CPU;
    if (cur_runnable && !cur_is_idle) {
        struct proces_ext *ce = ext_of(cur);
        uint32_t req = ce->migrate_to;
        ce->migrate_to = NO_CPU;
        if (!((ce->affinity >> cpu) & 1U)) req = select_cpu_excl(cur, 1U << cpu);
        if (req < ncpus() && req != cpu && ((ce->affinity >> req) & 1U)) mig = req;
    }

    /* Szybka sciezka (wiekszosc tickow): zadanie dziala dalej, a w kolejce nie ma nikogo
     * o wyzszym priorytecie - wracamy bez brania blokady kolejki. Nieaktualny odczyt
     * kosztuje co najwyzej jeden tick opoznienia (dodatkowo budzi IPI z sched_enqueue). */
    if (cur_runnable && !cur_is_idle && mig == NO_CPU && !expired) {
        int hp = prio_peek_highest(rq);
        if (hp < 0 || hp >= prio_clamp(cur->priority)) return;
    }

    struct proces *next = 0;

    if (cur_is_idle && !__atomic_load_n(&rq->nr_running, __ATOMIC_RELAXED)) {
        /* bezczynny rdzen z pusta kolejka: bez blokady, od razu proba sciagniecia pracy */
        if (cur_runnable && expired && cur->time_slice == 0) cur->time_slice = time_slice_for(cur);
    } else {
        tlock_lock(&rq->lock);

        int limit;
        if (!cur_runnable || cur_is_idle || mig != NO_CPU || yield) {
            limit = (int)NR_PRIORITIES - 1;
        } else {
            int cp = prio_clamp(cur->priority);
            limit = expired ? cp : cp - 1;
        }
        if (limit >= 0) next = sched_claim(rq_pop_best_locked(rq, limit));

        rq_update_min_vruntime(rq, next, (cur_runnable && !cur_is_idle) ? cur : 0);

        if (cur_runnable && expired && cur->time_slice == 0) cur->time_slice = time_slice_for(cur);

        if ((next || (idle && expired)) && cur_runnable && !cur_is_idle && mig == NO_CPU) {
            /* CAS: nie wskrzeszamy zadania zabitego w miedzyczasie przez inny CPU */
            if (state_cas(cur, PROCES_RUNNING, PROCES_READY)) runq_enqueue_locked(cur, cpu);
        }
        tlock_unlock(&rq->lock);
    }

    if (!next && (!cur_runnable || cur_is_idle || mig != NO_CPU ||
                  (cur_runnable && expired && !cur_is_idle))) {
        next = sched_claim(balance_pull(cpu));
        if (!next && !cur_is_idle && idle) {
            next = idle;
            __atomic_store_n(&ext_of(idle)->on_cpu, 1U, __ATOMIC_RELEASE);
            state_set(idle, PROCES_RUNNING);
        }
    }

    if (next && next != cur) {
        if (cur) sched_sprawdz_stos(cur);
        sched_sprawdz_stos(next);
        sched_sprawdz_ramke(next);
        if (cur && cur_runnable && !cur_is_idle && mig != NO_CPU &&
            state_cas(cur, PROCES_RUNNING, PROCES_READY)) {
            cur->cpu = mig;
            cur->nr_migrations++;
            sched_enqueue(cur);               /* on_cpu=1 chroni je przed przejeciem przed koncem przelaczenia */
        }
        if (cur) {
            cur->ctx_switches++;
            if (!cur_is_idle) last_prev_s[cpu].v = cur;
        }
        current_cpu[cpu] = next;
        current_process = next;
        next->cpu = cpu;
        next->exec_start = global_ticks;
        gdt_tss()->esp0 = next->kernel_stack;
#if SCHED_TRACE
        kprint("[sched] ");
        kprint(cur ? cur->name : "(brak)");
        kprint(" -> ");
        kprint(next->name);
        kprint("\n");
#endif
    }
}

/* Eksportowany wrapper dla kodu asm (timer_entry.S: kontekst_przelacz_recznie). */
extern "C" void schedule_cpu_wrapper(void) {
    schedule_cpu(cpu_id(), 0);
}

/* ------------------------------------------------------------------------- */
/* Dobrowolne przelaczenie kontekstu (poza przerwaniem)                      */
/* ------------------------------------------------------------------------- */

static int sched_yield_flag[SMP_MAX_CPUS];

/* Buduje na stosie te sama ramke co timer (eflags, cs, eip, eax, ebx, ecx, edx,
 * esi, edi, ebp, ds, es, fs, gs), wiec takie zadanie moze wznowic zarowno ten kod,
 * jak i kontekst_przywroc. Wolac z wylaczonymi przerwaniami. */
extern "C" void sched_przelacz_asm(void);
__asm__(
    ".text\n"
    ".globl sched_przelacz_asm\n"
    "sched_przelacz_asm:\n"
    "    popl %ecx\n"              /* adres powrotu */
    "    pushfl\n"
    "    pushl %cs\n"
    "    pushl %ecx\n"
    "    pushl %eax\n"
    "    pushl %ebx\n"
    "    pushl %ecx\n"
    "    pushl %edx\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    pushl %ebp\n"
    "    pushl %ds\n"
    "    pushl %es\n"
    "    pushl %fs\n"
    "    pushl %gs\n"
    "    movl %esp, %eax\n"
    "    cld\n"
    "    pushl %eax\n"
    "    call sched_przelacz_c\n"
    "    movl %eax, %esp\n"        /* stos nowego (lub tego samego) zadania */
    "    popl %gs\n"
    "    popl %fs\n"
    "    popl %es\n"
    "    popl %ds\n"
    "    popl %ebp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %edx\n"
    "    popl %ecx\n"
    "    popl %ebx\n"
    "    popl %eax\n"
    "    iret\n"
);

extern "C" uint32_t sched_przelacz_c(uint32_t esp) {
    uint32_t cpu = cpu_id();
    struct proces *prev = current_cpu[cpu];
    if (!prev) return esp;
    prev->regs.esp = esp;                      /* zapis PRZED zmiana current_process */
    schedule_cpu(cpu, sched_yield_flag[cpu]);
    struct proces *next = current_cpu[cpu];
    if (next == prev) return esp;
    __asm__ volatile("mov %0, %%cr3" :: "r"(next->page_directory) : "memory");
    return next->regs.esp;
}

/* Proces mogl byc w trakcie syscalla, ktory ma juz w regs.esp swoja ramke wejsciowa,
 * dlatego po wznowieniu przywracamy poprzednia wartosc. */
static void sched_przelacz(struct proces *cur, int yield) {
    uint32_t saved_esp = cur->regs.esp;
    sched_yield_flag[cpu_id()] = yield;
    sched_przelacz_asm();
    cur->regs.esp = saved_esp;
}

/* Czeka na przerwanie. Timer w tym czasie nadpisuje regs.esp, wiec tez go przywracamy. */
static void sched_czekaj_na_irq(struct proces *cur) {
    uint32_t saved_esp = cur->regs.esp;
    __asm__ volatile("sti; hlt; cli" ::: "memory");
    cur->regs.esp = saved_esp;
}

/* ------------------------------------------------------------------------- */
/* Tablica procesow                                                          */
/* ------------------------------------------------------------------------- */

/* Atomowo rezerwuje wolny slot (nadaje pid), zeby dwa CPU nie dostaly tego samego. */
static struct proces *proces_claim_slot(void) {
    struct proces *p = 0;
    uint32_t f = tlock_irqsave(&table_lock);
    for (uint32_t i = 0; i < MAX_PROCESSES; i++) {
        /* tylko pid == 0: proces_kill zeruje pid na samym koncu */
        if (__atomic_load_n(&process_table[i].pid, __ATOMIC_ACQUIRE) == 0 &&
            !__atomic_load_n(&proc_ext[i].on_cpu, __ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&proc_ext[i].reap_pd, __ATOMIC_ACQUIRE)) {
            p = &process_table[i];
            p->kernel_stack = 0;
            p->page_directory = 0;
            state_set(p, PROCES_READY);
            p->pid = next_pid++;
            user_kernel_stacks[i][0] = SCHED_STACK_MAGIC;
            break;
        }
    }
    tlock_irqrestore(&table_lock, f);
    if (p) __atomic_fetch_add(&process_count, 1U, __ATOMIC_SEQ_CST);
    return p;
}

static void proces_release_slot(struct proces *p) {
    state_set(p, PROCES_TERMINATED);
    __atomic_store_n(&p->pid, 0, __ATOMIC_RELEASE);
    __atomic_fetch_sub(&process_count, 1U, __ATOMIC_SEQ_CST);
}

struct proces *proces_find(uint32_t pid) {
    if (!pid) return 0;
    for (uint32_t i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid) return &process_table[i];
    }
    return 0;
}

static void proces_copy_name(struct proces *p, const char *name) {
    for (uint32_t i = 0; i < 32; i++) p->name[i] = 0;
    for (uint32_t i = 0; i < 31 && name && name[i]; i++) p->name[i] = name[i];
}

/* Wspolna inicjalizacja pol schedulera dla nowo zarezerwowanego slotu. */
static void proces_init_common(struct proces *p, uint32_t entry_point, uint32_t arg, const char *name) {
    p->entry_point = entry_point;
    p->arg = arg;
    p->heap_start = USER_MEM_START;
    p->heap_break = USER_MEM_START;
    p->window = 0;
    p->run_next = 0;
    p->run_prev = 0;
    p->wait_next = 0;
    p->wait_prev = 0;
    p->sched_class = SCHED_NORMAL;
    p->priority = 120;
    p->static_priority = 120;
    p->time_slice = time_slice_for(p);
    p->vruntime = 0;
    p->sum_exec_runtime = 0;
    p->exec_start = global_ticks;
    p->wait_start = 0;
    p->sleep_until = 0;
    p->period = 0;
    p->deadline = 0;
    p->cpu = cpu_id();
    p->preempt_count = 0;
    p->prio_inherited = 0;
    p->original_prio = p->priority;
    p->policy = 0;
    p->nr_wakeups = 0;
    p->nr_migrations = 0;
    p->nr_blocked = 0;
    p->sleep_ticks = 0;
    p->ctx_switches = 0;
    p->is_driver = 0;
    p->driver_handle = 0xFFFFFFFFU;
    p->driver_poll_interval = 0;
    p->driver_last_poll = 0;

    struct proces_ext *e = ext_of(p);
    e->affinity = 0xFFFFFFFFU;
    e->util = SCHED_NEW_TASK_UTIL;
    e->util_stamp = global_ticks;
    e->on_cpu = 0;
    e->rq_cpu = NO_CPU;
    e->migrate_to = NO_CPU;
    e->qutil = 0;
    e->qperf = 0;
    e->qprio = 0;
    e->oom_adj = 0;
    e->rss_pages = 0;
    e->oom_doomed = 0;
    e->oom_skip = 0;
    e->okno_event = 0;

    proces_copy_name(p, name);
    for (uint32_t i = 0; i < MAX_OKNA_PROCESU; i++) p->okna_uzyte[i] = 0;
}

/* Idle nigdy nie trafia do kolejki (inaczej inny CPU moglby je przejac w trakcie tworzenia). */
void sched_init_cpu_idle(uint32_t c) {
    if (c >= SMP_MAX_CPUS || idle_task[c]) return;
    struct proces *idle = proces_claim_slot();
    if (!idle) return;
    proces_init_common(idle, (uint32_t)proces_idle_loop, 0, "idle");
    idle->page_directory = (uint32_t *)kernel_page_dir_phys;
    idle->kernel_stack = (uint32_t)&user_kernel_stacks[idle - process_table][SCHED_STACK_WORDS];
    proces_ustaw_stos_jadra(idle, (uint32_t)proces_idle_loop, 0);
    idle->sched_class = SCHED_IDLE;
    idle->priority = IDLE_PRIORITY;
    idle->static_priority = IDLE_PRIORITY;
    idle->time_slice = 1U;
    idle->cpu = c;
    ext_of(idle)->affinity = 1U << c;
    idle_task[c] = idle;
}

void proces_init(void) {
    for (uint32_t i = 0; i < SMP_MAX_CPUS; i++) {
        for (uint32_t j = 0; j < PRIO_WORDS; j++) cpu_rq[i].prio_bitmap[j] = 0;
        for (uint32_t j = 0; j < NR_PRIORITIES; j++) {
            cpu_rq[i].prio_head[j] = 0;
            cpu_rq[i].prio_tail[j] = 0;
        }
        cpu_rq[i].nr_running = 0;
        cpu_rq[i].util_sum = 0;
        cpu_rq[i].nr_perf = 0;
        cpu_rq[i].min_vruntime = 0;
        cpu_rq[i].lock.all = 0;
        cpu_meta[i].util = 0;
        cpu_meta[i].idle_ticks = 0;
        current_cpu[i] = 0;
        idle_task[i] = 0;
        last_prev_s[i].v = 0;
    }
    for (uint32_t i = 0; i < MAX_PROCESSES; i++) {
        struct proces *p = &process_table[i];
        p->pid = 0;
        p->state = PROCES_TERMINATED;
        p->page_directory = 0;
        p->kernel_stack = 0;
        p->user_stack = 0;
        p->run_next = 0;
        p->run_prev = 0;
        p->wait_next = 0;
        p->wait_prev = 0;
        p->window = 0;
        proc_ext[i].affinity = 0xFFFFFFFFU;
        proc_ext[i].util = 0;
        proc_ext[i].util_stamp = 0;
        proc_ext[i].on_cpu = 0;
        proc_ext[i].rq_cpu = NO_CPU;
        proc_ext[i].migrate_to = NO_CPU;
        proc_ext[i].qutil = 0;
        proc_ext[i].qperf = 0;
        proc_ext[i].qprio = 0;
        proc_ext[i].reap_pd = 0;
        proc_ext[i].oom_adj = 0;
        proc_ext[i].rss_pages = 0;
        proc_ext[i].oom_doomed = 0;
        proc_ext[i].oom_skip = 0;
    }
    wait_head = 0;
    wait_tail = 0;
    sleep_head = 0;
    sleep_tail = 0;
    waitq_lock.all = 0;
    table_lock.all = 0;
    oom_init();
    cpu_parked_mask = 0;
    rq_busy_mask = 0;
    cpu_over_mask = 0;
    current_process = 0;
    next_pid = 1;
    process_count = 0;
    g_ticks.v = 0;
    g_tick_seq.v = 0;

    asm volatile("mov %%cr3, %0" : "=r"(kernel_page_dir_phys));

    sched_register_this_cpu();

    for (uint32_t c = 0; c < ncpus(); c++) sched_init_cpu_idle(c);
}

struct proces *proces_przygotuj(uint32_t entry_point, const char *name, uint32_t arg) {
    if (process_count >= MAX_PROCESSES) return 0;
    struct proces *p = proces_claim_slot();
    if (!p) return 0;

    proces_init_common(p, entry_point, arg, name);
    p->page_directory = proces_klonuj_page_directory();
    if (!p->page_directory) {
        proces_release_slot(p);
        return 0;
    }

    proces_ustaw_stos(p, entry_point, arg);
    p->cpu = select_cpu(p);
    return p;
}

struct proces *proces_stworz(uint32_t entry_point, const char *name, uint32_t arg) {
    struct proces *p = proces_przygotuj(entry_point, name, arg);
    if (!p) return 0;
    sched_enqueue(p);
    return p;
}

/* Zabija proces BEZ przelaczania kontekstu (przerwania wylaczone).
 * Zwraca 1, jesli zabity zostal proces biezacy - wolajacy musi wtedy przelaczyc zadanie. */
static int proces_kill(uint32_t pid, uint32_t cpu) {
    tlock_lock(&waitq_lock);                   /* jeden zabojca naraz + brak wyscigu z wakeup/block */
    struct proces *p = proces_find(pid);
    if (!p || is_idle_task(p) || state_is(p, PROCES_TERMINATED)) {
        tlock_unlock(&waitq_lock);
        return 0;
    }

    struct proces_ext *e = ext_of(p);
    int was_current = (current_cpu[cpu] == p);
    struct okno *windows[MAX_OKNA_PROCESU + 1U];
    uint32_t window_count = 0;
    if (p->window && p->window->otwarte) windows[window_count++] = p->window;
    for (uint32_t i = 0; i < MAX_OKNA_PROCESU; i++) {
        if (p->okna[i].otwarte && &p->okna[i] != p->window)
            windows[window_count++] = &p->okna[i];
    }
    if (p->kernel_stack && (p->state == PROCES_BLOCKED || p->state == PROCES_SLEEPING)) {
        wait_remove_any_locked(p);
    }
    uint32_t *pd = p->page_directory;
    p->page_directory = 0;
    if (pd && pd != (uint32_t *)kernel_page_dir_phys) {
        __atomic_store_n(&e->reap_pd, pd, __ATOMIC_SEQ_CST);
    }
    state_set(p, PROCES_TERMINATED);           /* od teraz nikt go nie wstawi ani nie przejmie */
    sched_try_dequeue(p);
    tlock_unlock(&waitq_lock);

    for (uint32_t i = 0; i < window_count; i++) okno_zamknij(windows[i]);

    tlock_lock(&waitq_lock);
    __atomic_store_n(&p->pid, 0, __ATOMIC_RELEASE);
    __atomic_fetch_sub(&process_count, 1U, __ATOMIC_SEQ_CST);
    tlock_unlock(&waitq_lock);

    if (!__atomic_load_n(&e->on_cpu, __ATOMIC_SEQ_CST)) {
        uint32_t *mine = __atomic_exchange_n(&e->reap_pd, (uint32_t *)0, __ATOMIC_SEQ_CST);
        if (mine) proces_free_user_space(mine);
    }

    if (smp_send_resched_ipi && !was_current) {
        for (uint32_t c = 0; c < ncpus(); c++) {
            if (c != cpu && current_cpu[c] == p) smp_send_resched_ipi(c);
        }
    }
    return was_current;
}

void proces_zakoncz(uint32_t pid) {
    if (!pid) return;
    uint32_t f = irq_save();
    uint32_t cpu = cpu_id();
    struct proces *cur = current_cpu[cpu];
    int kernel_task = cur && cur->page_directory == (uint32_t *)kernel_page_dir_phys;
    if (proces_kill(pid, cpu)) {
        if (kernel_task) {
            sched_przelacz(cur, 0);            /* zadanie jadra: juz tu nie wraca */
        } else {
            /* wyjscie przez syscall: asm zaraz wykona kontekst_przywroc */
            schedule_cpu(cpu, 0);
        }
    }
    irq_restore(f);
}

void proces_tick(void) {
    uint32_t f = irq_save();
    uint32_t cpu = cpu_id();

    if (cpu == 0) ticks_inc();
    uint64_t now = global_ticks;

    struct proces *sh = __atomic_load_n(&sleep_head, __ATOMIC_RELAXED);
    if (sh && sh->sleep_until <= now && tlock_trylock(&waitq_lock)) {
        while (sleep_head && sleep_head->sleep_until <= now) {
            struct proces *w = sleep_head;
            sleep_remove_locked(w);
            w->sleep_until = 0;
            state_set(w, PROCES_READY);
            w->nr_wakeups++;
            util_decay(w);
            uint32_t target = select_cpu(w);
            if (target != w->cpu) w->nr_migrations++;
            w->cpu = target;
            sched_enqueue(w);
        }
        tlock_unlock(&waitq_lock);
    }

    if (cpu == 0 && (((uint32_t)now) & (OOM_CHECK_INTERVAL - 1U)) == 0U) oom_tick(now);
    oom_reap_current(cpu);                      /* tylko zabija; przelaczy schedule_cpu na koncu */

    struct proces *cur = current_cpu[cpu];
    int busy = cur && cur != idle_task[cpu] && cur->state == PROCES_RUNNING;
    struct cpu_meta_t *m = &cpu_meta[cpu];
    if (busy) {
        m->util += (1024U - m->util) >> 4;
        m->idle_ticks = 0;
    } else {
        m->util -= m->util >> 4;
        m->idle_ticks++;
    }

    if (cur && cur->state == PROCES_RUNNING) {
        cur->sum_exec_runtime += TICK_NS;
        cur->vruntime += TICK_NS;
        if (cur->time_slice > 0) cur->time_slice--;
        if (busy) {
            /* util niezalezne od rdzenia: dazy do pojemnosci biezacego CPU, a nie do 1024.
             * Zadanie, ktore calkowicie zapelnia E-core, ma util ~512 i zostaje uznane za misfit. */
            struct proces_ext *e = ext_of(cur);
            int32_t d = (int32_t)cap_of(cpu) - (int32_t)e->util;
            e->util = (uint32_t)((int32_t)e->util + (d >> 5));
            e->util_stamp = now;
        }
    }

    /* Znacznik przeciazenia CPU: >80% pojemnosci i (to maly rdzen LUB ktos czeka w kolejce).
     * Pojedyncze zadanie zajmujace caly P-core nie wylacza trybu EAS. Zapis tylko przy zmianie. */
    {
        uint32_t bit = 1U << cpu;
        uint32_t ccap = cap_of(cpu);
        int over = ((uint64_t)cpu_weight(cpu) * 1280U > (uint64_t)ccap * 1024U) &&
                   (ccap < max_cap || cpu_rq[cpu].nr_running > 0);
        uint32_t om = __atomic_load_n(&cpu_over_mask, __ATOMIC_RELAXED);
        if (over && !(om & bit)) __atomic_fetch_or(&cpu_over_mask, bit, __ATOMIC_RELAXED);
        else if (!over && (om & bit)) __atomic_fetch_and(&cpu_over_mask, ~bit, __ATOMIC_RELAXED);
    }

    if (cpu == 0 && (((uint32_t)now) & (SCHED_ENERGY_INTERVAL - 1U)) == 0U) energy_manage();

    if (busy && ((((uint32_t)now) + cpu) & (SCHED_BALANCE_INTERVAL - 1U)) == 0U) {
        misfit_check(cpu, cur);                 /* migracja biezacego zadania (wykona schedule_cpu) */
        if (ext_of(cur)->migrate_to == NO_CPU) {
            struct proces *pulled = balance_pull(cpu);
            if (pulled) sched_enqueue(pulled);
        }
    }

    schedule_cpu(cpu, 0);
    irq_restore(f);
}

struct proces *proces_aktualny(void) {
    uint32_t f = irq_save();                   /* bez migracji miedzy cpu_id() a odczytem */
    struct proces *p = current_cpu[cpu_id()];
    irq_restore(f);
    return p;
}

void proces_yield(void) {
    uint32_t f = irq_save();
    uint32_t cpu = cpu_id();
    struct proces *cur = current_cpu[cpu];
    if (!cur) {
        irq_restore(f);
        return;
    }

    /* Sterownik odpytujacy w petli spi przez swoj poll_interval (w tickach),
     * zamiast zajmowac rdzen z priorytetem 10. */
    if (cur->is_driver && cur->driver_poll_interval) {
        uint64_t until = global_ticks + cur->driver_poll_interval;
        irq_restore(f);
        proces_sleep_until(until);
        return;
    }

    uint32_t before = cur->ctx_switches;
    sched_przelacz(cur, 1);
    if (cur->ctx_switches == before && (f & 0x200U)) {
        /* nie ma komu oddac CPU: spij do najblizszego przerwania zamiast krecic petla. */
        sched_czekaj_na_irq(cur);
    }
    irq_restore(f);
}

uint32_t proces_pobierz_pid(void) {
    struct proces *p = proces_aktualny();
    if (p) return p->pid;
    return 0;
}

void proces_sleep_until(uint64_t ticks) {
    uint32_t f = irq_save();
    uint32_t cpu = cpu_id();
    struct proces *cur = current_cpu[cpu];
    if (!cur || cur == idle_task[cpu] || ticks <= global_ticks) {
        irq_restore(f);
        return;
    }

    tlock_lock(&waitq_lock);
    if (state_cas(cur, PROCES_RUNNING, PROCES_SLEEPING)) {   /* nie wskrzeszaj zabitego */
        cur->sleep_until = ticks;
        cur->sleep_ticks++;
        sleep_insert_locked(cur);
    }
    tlock_unlock(&waitq_lock);

    sched_przelacz(cur, 0);
    irq_restore(f);
}

void proces_block(void) {
    uint32_t f = irq_save();
    uint32_t cpu = cpu_id();
    struct proces *cur = current_cpu[cpu];
    if (!cur || cur == idle_task[cpu]) {
        irq_restore(f);
        return;
    }

    tlock_lock(&waitq_lock);
    if (state_cas(cur, PROCES_RUNNING, PROCES_BLOCKED)) {
        cur->nr_blocked++;
        waitq_enqueue_locked(cur);
    }
    tlock_unlock(&waitq_lock);

    sched_przelacz(cur, 0);
    irq_restore(f);
}

void proces_wakeup(struct proces *p) {
    if (!p) return;
    uint32_t f = tlock_irqsave(&waitq_lock);
    ext_of(p)->okno_event = 1U;
    if (p->kernel_stack && (p->state == PROCES_BLOCKED || p->state == PROCES_SLEEPING)) {
        wait_remove_any_locked(p);
        p->sleep_until = 0;
        state_set(p, PROCES_READY);
        p->nr_wakeups++;
        util_decay(p);
        uint32_t target = select_cpu(p);
        if (target != p->cpu) p->nr_migrations++;
        p->cpu = target;
        sched_enqueue(p);
    }
    tlock_irqrestore(&waitq_lock, f);
}

int proces_set_priority(uint32_t pid, int32_t priority) {
    struct proces *p = proces_find(pid);
    if (!p) return -1;
    uint32_t f = irq_save();
    int queued = sched_try_dequeue(p);         /* wstawiamy z powrotem tylko to, co sami zdjelismy */
    int old = p->priority;
    p->priority = priority;
    p->original_prio = priority;
    p->time_slice = time_slice_for(p);
    if (queued) sched_enqueue(p);
    irq_restore(f);
    return old;
}

int proces_set_sched_class(uint32_t pid, sched_class_t cls) {
    struct proces *p = proces_find(pid);
    if (!p) return -1;
    uint32_t f = irq_save();
    int queued = sched_try_dequeue(p);
    p->sched_class = cls;
    p->time_slice = time_slice_for(p);
    if (queued) {
        p->cpu = select_cpu(p);
        sched_enqueue(p);
    }
    irq_restore(f);
    return 0;
}

int proces_set_affinity(uint32_t pid, uint32_t mask) {
    mask &= mask_cpus();
    if (!mask) return -1;
    struct proces *p = proces_find(pid);
    if (!p || is_idle_task(p)) return -1;
    uint32_t f = irq_save();
    ext_of(p)->affinity = mask;
    /* zadanie w kolejce na zlym CPU przenosimy od razu; dzialajace - schedule_cpu przy najblizszym ticku */
    if (!((mask >> p->cpu) & 1U) && sched_try_dequeue(p)) {
        p->cpu = select_cpu(p);
        p->nr_migrations++;
        sched_enqueue(p);
    }
    irq_restore(f);
    return 0;
}

uint32_t proces_get_affinity(uint32_t pid) {
    struct proces *p = proces_find(pid);
    if (!p) return 0;
    return ext_of(p)->affinity;
}

int proces_get_stats(uint32_t pid, struct proces *out) {
    struct proces *p = proces_find(pid);
    if (!p || !out) return -1;
    *out = *p;
    return 0;
}

uint32_t *proces_klonuj_page_directory(void) {
    uint32_t *new_dir = (uint32_t *)oom_alloc_frame();
    if (!new_dir) return 0;
    uint32_t *kernel_dir = (uint32_t *)kernel_page_dir_phys;

    for (int i = 0; i < 1024; i++) new_dir[i] = 0;

    for (int i = 0; i < 256; i++) {
        if ((uint32_t)i < (USER_MEM_START >> 22) ||
            (uint32_t)i >= ((USER_MEM_END + 0x3FFFFFU) >> 22))
            new_dir[i] = kernel_dir[i];
    }

    uint32_t *user_pt = (uint32_t *)oom_alloc_frame();
    if (!user_pt) { paging_free_frame(new_dir); return 0; }
    for (int i = 0; i < 1024; i++) user_pt[i] = 0;

    new_dir[USER_MEM_START >> 22] = ((uint32_t)user_pt | PAGE_PRESENT | PAGE_READWRITE | PAGE_USER);

    uint32_t stack_frame = (uint32_t)oom_alloc_frame();
    if (!stack_frame) { paging_free_frame(user_pt); paging_free_frame(new_dir); return 0; }
    for (uint32_t i = 0; i < PAGE_SIZE / sizeof(uint32_t); i++)
        ((uint32_t *)stack_frame)[i] = 0;
    map_page(user_pt, USER_STACK_TOP - PAGE_SIZE, stack_frame,
             PAGE_PRESENT | PAGE_READWRITE | PAGE_USER);

    uint32_t *fb_pt = (uint32_t *)oom_alloc_frame();
    if (!fb_pt) { paging_free_frame((void *)stack_frame); paging_free_frame(user_pt); paging_free_frame(new_dir); return 0; }
    for (int i = 0; i < 1024; i++) fb_pt[i] = 0;
    for (int i = 0; i < 1024; i++) {
        map_page(fb_pt, 0xFD000000 + i * PAGE_SIZE, 0xFD000000 + i * PAGE_SIZE, PAGE_PRESENT | PAGE_READWRITE);
    }
    new_dir[0xFD000000 >> 22] = ((uint32_t)fb_pt | PAGE_PRESENT | PAGE_READWRITE);

    return new_dir;
}

uint32_t proces_get_kernel_page_dir(void)
{
    return kernel_page_dir_phys;
}

struct proces *proces_stworz_sterownik(uint32_t entry_point, const char *name, uint32_t arg, uint32_t poll_interval)
{
    if (process_count >= MAX_PROCESSES) return 0;

    struct proces *p = proces_claim_slot();
    if (!p) return 0;

    proces_init_common(p, entry_point, arg, name);
    p->page_directory = (uint32_t *)kernel_page_dir_phys;
    p->sched_class = SCHED_CRITICAL;
    p->priority = 10;
    p->static_priority = 10;
    p->time_slice = 4U;
    p->original_prio = p->priority;
    p->is_driver = 1;
    /* 0 oznaczaloby petle z priorytetem 10, ktora glodzi okna (priorytet 120) */
    p->driver_poll_interval = poll_interval ? poll_interval : 1U;

    /* stos przypisany do slotu (zwalnia sie razem z nim) i ta sama ramka co reszta zadan jadra */
    p->kernel_stack = (uint32_t)&user_kernel_stacks[p - process_table][SCHED_STACK_WORDS];
    proces_ustaw_stos_jadra(p, entry_point, arg);

    p->cpu = select_cpu(p);
    sched_enqueue(p);
    return p;
}

/* ------------------------------------------------------------------------- */
/* Procesy okien                                                             */
/* ------------------------------------------------------------------------- */

typedef void (*okno_obsluga_fn)(struct okno *okno);
static okno_obsluga_fn okno_obsluga = 0;

/* Ustaw przed rejestracja okien: funkcja rysujaca / obslugujaca zdarzenia jednego okna. */
void okno_ustaw_obsluge(okno_obsluga_fn fn) {
    __atomic_store_n(&okno_obsluga, fn, __ATOMIC_RELEASE);
}

/* Spi do proces_wakeup(), najdluzej OKNO_REFRESH_TICKS. */
static void okno_czekaj(void) {
    uint32_t f = irq_save();
    struct proces *cur = current_cpu[cpu_id()];
    tlock_lock(&waitq_lock);
    if (!ext_of(cur)->okno_event && state_cas(cur, PROCES_RUNNING, PROCES_SLEEPING)) {
        cur->sleep_until = global_ticks + OKNO_REFRESH_TICKS;
        cur->sleep_ticks++;
        sleep_insert_locked(cur);
    }
    ext_of(cur)->okno_event = 0;
    tlock_unlock(&waitq_lock);
    sched_przelacz(cur, 0);
    irq_restore(f);
}

/* Kod wykonywany przez kazdy proces okna (ring 0, wlasny stos). */
static void proces_okna_loop(void) {
    struct proces *ja = proces_aktualny();
    for (;;) {
        okno_obsluga_fn fn = __atomic_load_n(&okno_obsluga, __ATOMIC_ACQUIRE);
        if (fn && ja->window) fn(ja->window);
        okno_czekaj();
    }
}

void proces_rejestruj_okno(const char *nazwa, struct okno *okno) {
    for (uint32_t i = 0; i < MAX_PROCESSES; i++) {
        struct proces *p = &process_table[i];
        if (p->pid != 0 && p->state != PROCES_TERMINATED) {
            int rowna = 1;
            for (uint32_t k = 0; k < 32; k++) {
                if (p->name[k] != (nazwa ? nazwa[k] : 0)) { rowna = 0; break; }
                if (p->name[k] == 0) break;
            }
            if (rowna) {
                p->window = okno;
                proces_wakeup(p);              /* budzi tylko jesli BLOCKED/SLEEPING; nie psuje kolejki */
                return;
            }
        }
    }

    /* Nie ma programu o tej nazwie: okno dostaje wlasny proces. */
    if (process_count >= MAX_PROCESSES) return;
    struct proces *p = proces_claim_slot();
    if (!p) return;
    proces_init_common(p, (uint32_t)proces_okna_loop, 0, nazwa);
    p->window = okno;
    p->page_directory = (uint32_t *)kernel_page_dir_phys;
    p->kernel_stack = (uint32_t)&user_kernel_stacks[p - process_table][SCHED_STACK_WORDS];
    p->user_stack = 0;
    p->sched_class = SCHED_INTERACTIVE;
    p->time_slice = time_slice_for(p);
    proces_ustaw_stos_jadra(p, (uint32_t)proces_okna_loop, 0);
    p->cpu = select_cpu(p);
    sched_enqueue(p);
}

/* ------------------------------------------------------------------------- */
/* Interfejs kolejki                                                         */
/* ------------------------------------------------------------------------- */

void sched_enqueue(struct proces *p) {
    uint32_t cpu = p->cpu;
    if (cpu >= SMP_MAX_CPUS) cpu = 0;
    if (!((usable_mask() >> cpu) & 1U)) {
        p->cpu = select_cpu(p);                /* odblokuje rdzen, jesli to naprawde potrzebne */
        cpu = p->cpu;
    }
    p->cpu = cpu;
    uint32_t f = tlock_irqsave(&cpu_rq[cpu].lock);
    runq_enqueue_locked(p, cpu);
    tlock_irqrestore(&cpu_rq[cpu].lock, f);

    /* IPI, gdy docelowy rdzen jest bezczynny LUB wykonuje zadanie o nizszym priorytecie
     * (wywlaszczenie przy wybudzeniu - nie czekamy do konca kwantu / nastepnego ticku). */
    if (smp_send_resched_ipi && cpu != cpu_id()) {
        struct proces *rc = current_cpu[cpu];
        if (rc && (rc == idle_task[cpu] || prio_clamp(p->priority) < prio_clamp(rc->priority))) {
            smp_send_resched_ipi(cpu);
        }
    }
}

/* Wyscig z migracja (pull_from / drain_cpu) nie psuje list: kolejka wynika z rq_cpu.
 * Zwraca 1 tylko, jesli to TO wywolanie zdjelo zadanie z kolejki. */
static int sched_try_dequeue(struct proces *p) {
    struct proces_ext *e = ext_of(p);
    for (;;) {
        uint32_t c = __atomic_load_n(&e->rq_cpu, __ATOMIC_SEQ_CST);
        if (c >= SMP_MAX_CPUS) return 0;       /* NO_CPU: nie jest w zadnej kolejce */
        uint32_t f = tlock_irqsave(&cpu_rq[c].lock);
        if (e->rq_cpu == c) {
            runq_dequeue_locked(p, &cpu_rq[c]);
            tlock_irqrestore(&cpu_rq[c].lock, f);
            return 1;
        }
        tlock_irqrestore(&cpu_rq[c].lock, f);  /* zmienila sie w miedzyczasie - sprobuj ponownie */
    }
}


void sched_dequeue(struct proces *p, uint32_t cpu) {
    (void)cpu;
    sched_try_dequeue(p);
}

struct proces *sched_pick_next(uint32_t cpu) {
    if (cpu >= SMP_MAX_CPUS) cpu = 0;
    uint32_t f = tlock_irqsave(&cpu_rq[cpu].lock);
    struct proces *next = sched_pick_next_locked(cpu);
    tlock_irqrestore(&cpu_rq[cpu].lock, f);
    return next;
}

/* ------------------------------------------------------------------------- */
/* OOM killer                                                                */
/* ------------------------------------------------------------------------- */


extern uint32_t paging_free_frame_count(void) __attribute__((weak));
extern uint32_t paging_total_frame_count(void) __attribute__((weak));

struct oom_shrinker_slot {
    oom_shrinker_fn fn;
    void *ctx;
};

static struct oom_shrinker_slot oom_shrinkers[OOM_MAX_SHRINKERS];
static uint32_t oom_shrinker_count = 0;
static oom_log_fn oom_logger = 0;
static tlock_t oom_lock;
static uint32_t oom_victim_pid = 0;
static uint64_t oom_victim_deadline = 0;
static uint64_t oom_cooldown_until = 0;
static uint32_t oom_pressure = 0;
static uint32_t oom_low_pm = OOM_LOW_PERMILLE;
static uint32_t oom_min_pm = OOM_MIN_PERMILLE;
static struct oom_stats oom_stat;

static void oom_init(void) {
    oom_lock.all = 0;
    oom_victim_pid = 0;
    oom_victim_deadline = 0;
    oom_cooldown_until = 0;
    oom_pressure = 0;
}

static uint32_t oom_total_pages(void) {
    uint32_t t = paging_total_frame_count ? paging_total_frame_count() : 0U;
    if (!t) t = OOM_FALLBACK_TOTAL_PAGES;
    return t > 4000000U ? 4000000U : t;
}

static int oom_task_running(struct proces *p) {
    for (uint32_t c = 0; c < ncpus(); c++) {
        if (current_cpu[c] == p) return 1;
    }
    return 0;
}

static uint32_t oom_badness(struct proces *p, uint32_t total) {
    struct proces_ext *e = ext_of(p);
    if (p->pid == 0 || p->state == PROCES_TERMINATED) return 0;
    if (p->is_driver) return 0;
    if (p->sched_class == SCHED_REALTIME || p->sched_class == SCHED_CRITICAL) return 0;
    if (!p->page_directory || p->page_directory == (uint32_t *)kernel_page_dir_phys) return 0;
    if (e->oom_adj <= OOM_ADJ_IMMUNE || e->oom_skip) return 0;
    if (is_idle_task(p)) return 0;

    if (total > (1U << 20)) total = 1U << 20;
    uint32_t rss = e->rss_pages > (1U << 20) ? (1U << 20) : e->rss_pages;
    int32_t pages = (int32_t)(rss + OOM_PT_PAGES);
    int32_t pts = pages + (e->oom_adj * (int32_t)total) / 1000;
    if (p->sched_class == SCHED_BACKGROUND || p->sched_class == SCHED_IDLE) pts += pages >> 2;
    else if (p->sched_class == SCHED_INTERACTIVE) pts -= pages >> 2;
    return pts < 1 ? 1U : (uint32_t)pts;
}

static uint32_t oom_points_to_permille(uint32_t pts) {
    uint32_t total = oom_total_pages();
    if (total > (1U << 20)) total = 1U << 20;
    if (pts > total) pts = total;
    return (pts * 1000U) / total;
}

static int oom_kill_one(uint32_t want_pages, const char *reason, int *self_killed) {
    (void)want_pages;
    if (self_killed) *self_killed = 0;
    /* przerwania wylaczone, poki trzymamy oom_lock (inaczej oom_get_stats moze sie zakleszczyc) */
    uint32_t flags = irq_save();
    if (!tlock_trylock(&oom_lock)) { irq_restore(flags); return -1; }

    uint64_t now = global_ticks;
    if (oom_victim_pid) {
        struct proces *pv = proces_find(oom_victim_pid);
        if (pv && now < oom_victim_deadline) {
            tlock_irqrestore(&oom_lock, flags);
            return -1;
        }
        if (pv) ext_of(pv)->oom_skip = 1;
        oom_victim_pid = 0;
    }

    uint32_t total = oom_total_pages();
    uint32_t best_pts = 0, best_pid = 0, best_rss = 0;
    char name[32];
    name[0] = 0;

    uint32_t f = tlock_irqsave(&table_lock);
    for (uint32_t i = 0; i < MAX_PROCESSES; i++) {
        struct proces *p = &process_table[i];
        uint32_t pts = oom_badness(p, total);
        if (pts && (pts > best_pts || (pts == best_pts && p->pid > best_pid))) {
            best_pts = pts;
            best_pid = p->pid;
            best_rss = proc_ext[i].rss_pages;
            for (uint32_t k = 0; k < 32; k++) name[k] = p->name[k];
        }
    }
    tlock_irqrestore(&table_lock, f);

    if (!best_pid) {
        tlock_irqrestore(&oom_lock, flags);
        return 0;
    }

    struct proces *v = proces_find(best_pid);
    if (!v) {
        tlock_irqrestore(&oom_lock, flags);
        return 1;
    }

    uint32_t me = cpu_id();
    struct proces_ext *ve = ext_of(v);
    if (oom_task_running(v)) {
        __atomic_store_n(&ve->oom_doomed, 1U, __ATOMIC_RELEASE);
        for (uint32_t c = 0; c < ncpus(); c++) {
            if (current_cpu[c] != v) continue;
            if (c == me) { if (self_killed) *self_killed = 1; }
            else if (smp_send_resched_ipi) smp_send_resched_ipi(c);
        }
    } else {
        proces_kill(best_pid, me);
    }

    oom_victim_pid = best_pid;
    oom_victim_deadline = now + OOM_VICTIM_TIMEOUT_TICKS;
    oom_cooldown_until = now + OOM_COOLDOWN_TICKS;
    oom_stat.kills++;
    oom_stat.last_pid = best_pid;
    oom_stat.last_score = oom_points_to_permille(best_pts);
    oom_stat.last_tick = now;
    uint32_t score = oom_stat.last_score;
    oom_log_fn lg = oom_logger;
    tlock_irqrestore(&oom_lock, flags);

    if (lg) lg(name, best_pid, score, best_rss, reason);
    return 1;
}

static uint32_t oom_run_shrinkers(uint32_t want) {
    uint32_t n = __atomic_load_n(&oom_shrinker_count, __ATOMIC_ACQUIRE);
    if (n > OOM_MAX_SHRINKERS) n = OOM_MAX_SHRINKERS;
    uint32_t freed = 0;
    for (uint32_t i = 0; i < n && freed < want; i++) {
        oom_shrinker_fn fn = __atomic_load_n(&oom_shrinkers[i].fn, __ATOMIC_ACQUIRE);
        if (fn) freed += fn(want - freed, oom_shrinkers[i].ctx);
    }
    return freed;
}

/* Wolane z proces_tick (CPU 0, przerwania wylaczone). */
static void oom_tick(uint64_t now) {
    if (tlock_trylock(&oom_lock)) {
        if (oom_victim_pid) {
            struct proces *pv = proces_find(oom_victim_pid);
            if (!pv) {
                oom_victim_pid = 0;
            } else if (__atomic_load_n(&ext_of(pv)->oom_doomed, __ATOMIC_ACQUIRE) && !oom_task_running(pv)) {
                ext_of(pv)->oom_doomed = 0;
                proces_kill(oom_victim_pid, cpu_id());
            }
        }
        tlock_unlock(&oom_lock);
    }

    if (!paging_free_frame_count) return;

    uint32_t total = oom_total_pages();
    uint32_t freep = paging_free_frame_count();
    uint32_t low = (total * oom_low_pm) / 1000U;
    uint32_t min = (total * oom_min_pm) / 1000U;
    if (!min) min = 1U;
    if (low < min) low = min;

    if (freep >= low) {
        oom_pressure = 0;
        return;
    }
    oom_pressure++;

    uint32_t want = low - freep;
    if (oom_run_shrinkers(want)) {
        freep = paging_free_frame_count();
        if (freep >= low) {
            oom_pressure = 0;
            __atomic_fetch_add(&oom_stat.shrinker_saves, 1U, __ATOMIC_RELAXED);
            return;
        }
    }

    if (oom_victim_pid || now < oom_cooldown_until) return;
    int critical = freep < min;
    if (critical || oom_pressure >= OOM_PRESSURE_SAMPLES) {
        if (oom_kill_one(want, critical ? "critical-watermark" : "low-watermark", 0) > 0) {
            __atomic_fetch_add(&oom_stat.proactive_kills, 1U, __ATOMIC_RELAXED);
            oom_pressure = 0;
        }
    }
}

/* Wolane z proces_tick: NIE przelacza kontekstu (robi to jedno schedule_cpu na koncu ticku). */
static void oom_reap_current(uint32_t cpu) {
    struct proces *c = current_cpu[cpu];
    if (!c || c == idle_task[cpu]) return;
    struct proces_ext *e = ext_of(c);
    if (!__atomic_load_n(&e->oom_doomed, __ATOMIC_ACQUIRE)) return;
    uint32_t pid = c->pid;
    e->oom_doomed = 0;
    if (pid) proces_kill(pid, cpu);
}

void *oom_alloc_frame(void) {
    void *f = paging_alloc_frame();
    if (f) return f;
    __atomic_fetch_add(&oom_stat.alloc_failures, 1U, __ATOMIC_RELAXED);

    struct proces *me = proces_aktualny();
    if (me && __atomic_load_n(&ext_of(me)->oom_doomed, __ATOMIC_ACQUIRE)) return 0;

    for (uint32_t attempt = 0; attempt < OOM_ALLOC_RETRIES; attempt++) {
        if (oom_run_shrinkers(1U)) {
            f = paging_alloc_frame();
            if (f) {
                __atomic_fetch_add(&oom_stat.shrinker_saves, 1U, __ATOMIC_RELAXED);
                return f;
            }
        }

        int self = 0;
        int r = oom_kill_one(1U, "alloc-failure", &self);
        if (self) return 0;
        if (r == 0) break;

        for (uint32_t s = 0; s < OOM_WAIT_SPINS; s++) {
            if ((s & 63U) == 0U) {
                f = paging_alloc_frame();
                if (f) return f;
            }
            __builtin_ia32_pause();
        }
    }
    return paging_alloc_frame();
}

int oom_kill_for_memory(uint32_t want_pages, const char *reason) {
    return oom_kill_one(want_pages, reason ? reason : "manual", 0);
}

void oom_account(struct proces *p, int32_t delta_pages) {
    if (!p) return;
    struct proces_ext *e = ext_of(p);
    if (delta_pages >= 0) {
        __atomic_fetch_add(&e->rss_pages, (uint32_t)delta_pages, __ATOMIC_RELAXED);
        return;
    }
    uint32_t d = (uint32_t)(-delta_pages);
    uint32_t old = __atomic_load_n(&e->rss_pages, __ATOMIC_RELAXED);
    uint32_t nw;
    do {
        nw = old >= d ? old - d : 0U;
    } while (!__atomic_compare_exchange_n(&e->rss_pages, &old, nw, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
}

void oom_account_current(int32_t delta_pages) {
    oom_account(proces_aktualny(), delta_pages);
}

int oom_register_shrinker(oom_shrinker_fn fn, void *ctx) {
    if (!fn) return -1;
    uint32_t idx = __atomic_fetch_add(&oom_shrinker_count, 1U, __ATOMIC_SEQ_CST);
    if (idx >= OOM_MAX_SHRINKERS) {
        __atomic_fetch_sub(&oom_shrinker_count, 1U, __ATOMIC_SEQ_CST);
        return -1;
    }
    oom_shrinkers[idx].ctx = ctx;
    __atomic_store_n(&oom_shrinkers[idx].fn, fn, __ATOMIC_RELEASE);
    return 0;
}

void oom_set_logger(oom_log_fn fn) {
    oom_logger = fn;
}

void oom_set_watermarks(uint32_t low_permille, uint32_t min_permille) {
    if (low_permille > 1000U) low_permille = 1000U;
    if (min_permille > low_permille) min_permille = low_permille;
    oom_low_pm = low_permille;
    oom_min_pm = min_permille;
}

void oom_get_stats(struct oom_stats *out) {
    if (!out) return;
    uint32_t f = tlock_irqsave(&oom_lock);
    *out = oom_stat;
    tlock_irqrestore(&oom_lock, f);
}

int proces_set_oom_adj(uint32_t pid, int32_t adj) {
    struct proces *p = proces_find(pid);
    if (!p) return -1;
    if (adj < OOM_ADJ_MIN) adj = OOM_ADJ_MIN;
    if (adj > OOM_ADJ_MAX) adj = OOM_ADJ_MAX;
    ext_of(p)->oom_adj = adj;
    return 0;
}

int32_t proces_get_oom_adj(uint32_t pid) {
    struct proces *p = proces_find(pid);
    if (!p) return OOM_ADJ_MIN - 1;
    return ext_of(p)->oom_adj;
}

uint32_t proces_get_oom_score(uint32_t pid) {
    struct proces *p = proces_find(pid);
    if (!p) return 0;
    uint32_t pts = oom_badness(p, oom_total_pages());
    return pts ? oom_points_to_permille(pts) : 0U;
}