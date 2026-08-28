/* wordle_bfs.c  —  C99
 * Breadth-first expansion of abstract Wordle states using (guess,target) transitions.
 * Designed to show tractability with a small dictionary slice (first DICT_SIZE words).
 *
 * Build:
 *   cc -O3 -march=native -std=c99 wordle_bfs.c -o wordle
 *
 * Run (env toggles):
 *   DICT_SIZE=10 MAX_LAYERS=6 CAP_STATES=200000 DICT_PATH=/usr/share/dict/words ./wordle
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <assert.h>

/* ===================== Config knobs ===================== */

#ifndef WORD_LEN
#define WORD_LEN 5
#endif
#define ALPH 26
#define POSBIT(p) (1u << (p))
#define LIDX(c)   ((int)((c) - 'a'))

/* Defaults (overridable via ENV) */
static size_t   CFG_DICT_SIZE  = 10;            /* first N valid words for both guesses & answers */
static size_t   CFG_MAX_LAYERS = 8;             /* hard stop */
static size_t   CFG_CAP_STATES = 500000;        /* safety fuse on unique states */
static const char *CFG_DICT_PATH = "/usr/share/dict/words";

/* Read simple size_t env var (no error checking) */
static void load_env_overrides(void) {
    const char *s;
    if ((s = getenv("DICT_SIZE")))   CFG_DICT_SIZE  = (size_t)strtoull(s, NULL, 10);
    if ((s = getenv("MAX_LAYERS")))  CFG_MAX_LAYERS = (size_t)strtoull(s, NULL, 10);
    if ((s = getenv("CAP_STATES")))  CFG_CAP_STATES = (size_t)strtoull(s, NULL, 10);
    if ((s = getenv("DICT_PATH")))   CFG_DICT_PATH  = s;
}

/* ===================== Dictionary load ===================== */

static char (*GUESSES)[WORD_LEN] = NULL;
static size_t N_GUESSES = 0;

static char (*ANSWERS)[WORD_LEN] = NULL;
static size_t N_ANSWERS = 0;

/* Load first `limit` five-letter a-z words (lowercased, deduped) */
static int load_dict_first_n(const char *path, size_t limit,
                             char (**out_ptr)[WORD_LEN], size_t *out_n)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "Failed to open %s\n", path);
        return 0;
    }
    char (*arr)[WORD_LEN] = malloc(limit * sizeof(*arr));
    if (!arr) { fclose(f); return 0; }

    char buf[256];
    size_t n = 0;
    while (n < limit && fgets(buf, sizeof(buf), f)) {
        size_t len = strcspn(buf, "\r\n");
        if (len != WORD_LEN) continue;

        char w[WORD_LEN];
        int ok = 1;
        for (int i = 0; i < WORD_LEN; ++i) {
            unsigned char c = (unsigned char)buf[i];
            if (!isalpha(c)) { ok = 0; break; }
            c = (unsigned char)tolower(c);
            if (c < 'a' || c > 'z') { ok = 0; break; }
            w[i] = (char)c;
        }
        if (!ok) continue;

        int dup = 0;
        for (size_t j = 0; j < n; ++j) {
            if (memcmp(arr[j], w, WORD_LEN) == 0) { dup = 1; break; }
        }
        if (dup) continue;

        memcpy(arr[n], w, WORD_LEN);
        n++;
    }
    fclose(f);

    if (n == 0) { free(arr); return 0; }

    char (*out)[WORD_LEN] = malloc(n * sizeof(*out));
    if (!out) { free(arr); return 0; }
    memcpy(out, arr, n * sizeof(*out));
    free(arr);

    *out_ptr = out;
    *out_n = n;
    return 1;
}

/* Linear search is fine for small DICT_SIZE; replace later if needed */
static int word_to_index_answers(const char w[WORD_LEN]) {
    for (size_t i = 0; i < N_ANSWERS; ++i) {
        if (memcmp(ANSWERS[i], w, WORD_LEN) == 0) return (int)i;
    }
    return -1;
}

/* ===================== State model ===================== */

typedef struct {
    uint8_t minc[ALPH];          /* min count per letter (0..10), start 0 */
    uint8_t maxc[ALPH];          /* max count per letter (0..10), 10 = "unknown upper bound" */
    uint8_t green_pos[ALPH];     /* 5-bit: positions where the letter IS (greens) */
    uint8_t yellow_forbid[ALPH]; /* 5-bit: positions where the letter CANNOT be (yellows/grays) */
} WLState;

static inline WLState wl_init(void) {
    WLState s; memset(&s, 0, sizeof(s));
    for (int i = 0; i < ALPH; ++i) s.maxc[i] = 10;
    return s;
}

static inline int pop5(uint8_t x){
    x = (uint8_t)(x - ((x >> 1) & 0x55));
    x = (uint8_t)((x & 0x33) + ((x >> 2) & 0x33));
    return (x + (x >> 4)) & 0x0F;
}

static inline int wl_is_final(const WLState *s) {
    uint8_t occ = 0; int total = 0;
    for (int L = 0; L < ALPH; ++L) {
        uint8_t g = s->green_pos[L];
        if (occ & g) return 0;   /* conflicting greens on same position */
        occ |= g;
        total += pop5(g);
    }
    return (occ == 0x1F) && (total == WORD_LEN); /* exactly one green in each of 5 positions */
}

static inline int wl_final_to_word(const WLState *s, char out[WORD_LEN+1]) {
    if (!wl_is_final(s)) return 0;
    for (int p = 0; p < WORD_LEN; ++p) {
        int found = 0;
        for (int L = 0; L < ALPH; ++L) if (s->green_pos[L] & POSBIT(p)) {
            out[p] = (char)('a' + L); found = 1; break;
        }
        if (!found) return 0;
    }
    out[WORD_LEN] = '\0';
    return 1;
}

/* ===================== Normalize & hashing ===================== */

static inline void wl_normalize(WLState *s) {
    for (int L = 0; L < ALPH; ++L) {
        if (s->maxc[L] == 0) {               /* letter excluded entirely */
            s->minc[L] = 0;
            s->green_pos[L] = 0;
            s->yellow_forbid[L] = 0;
        } else {
            uint8_t g = s->green_pos[L];
            uint8_t t = (uint8_t)(g - ((g >> 1) & 0x55));
            t = (uint8_t)((t & 0x33) + ((t >> 2) & 0x33));
            int greens = (t + (t >> 4)) & 0x0F;
            if (greens == s->minc[L] && greens == s->maxc[L]) {
                /* All occurrences placed -> ban all other positions for that letter */
                s->yellow_forbid[L] = (uint8_t)(0x1F & ~s->green_pos[L]);
            }
        }
    }
}

static inline uint64_t wl_hash64(const WLState *s) {
    const uint8_t *p = (const uint8_t*)s;
    uint64_t h = 0xcbf29ce484222325ULL; /* FNV-1a 64-bit */
    for (size_t i = 0; i < sizeof(WLState); ++i) { h ^= p[i]; h *= 0x100000001b3ULL; }
    return h;
}

/* ===================== Transition ===================== */

typedef enum { FB_GRAY=0, FB_YELLOW=1, FB_GREEN=2 } FB;

static void wordle_feedback(const char guess[WORD_LEN],
                            const char answer[WORD_LEN],
                            uint8_t fb[WORD_LEN])
{
    uint8_t cnt[ALPH] = {0};
    for (int i = 0; i < WORD_LEN; ++i) cnt[LIDX(answer[i])]++;

    for (int i = 0; i < WORD_LEN; ++i) {
        if (guess[i] == answer[i]) {
            fb[i] = FB_GREEN;
            int L = LIDX(guess[i]);
            if (cnt[L] > 0) cnt[L]--;
        } else fb[i] = FB_GRAY;
    }
    for (int i = 0; i < WORD_LEN; ++i) if (fb[i] == FB_GRAY) {
        int L = LIDX(guess[i]);
        if (cnt[L] > 0) { fb[i] = FB_YELLOW; cnt[L]--; }
    }
}

static inline void clamp_counts(uint8_t *minc, uint8_t *maxc, int new_min, int new_max) {
    if (new_min > *minc) *minc = (uint8_t)(new_min > 10 ? 10 : new_min);
    if (new_max < *maxc) *maxc = (uint8_t)(new_max < 0 ? 0 : (new_max > 10 ? 10 : new_max));
    if (*minc > *maxc) *minc = *maxc;
}

enum { TR_INCONSISTENT = 0, TR_NOCHANGE = 1, TR_CHANGED = 2 };

static int apply_transition(const WLState *x,
                            const char guess[WORD_LEN],
                            const char answer[WORD_LEN],
                            WLState *y_out)
{
    WLState y = *x;
    uint8_t fb[WORD_LEN];
    wordle_feedback(guess, answer, fb);

    uint8_t gCount[ALPH] = {0};  /* times letter appears in guess */
    uint8_t mCount[ALPH] = {0};  /* matches (green+yellow) */

    for (int p = 0; p < WORD_LEN; ++p) {
        int Lg = LIDX(guess[p]);
        gCount[Lg]++;

        if (fb[p] == FB_GREEN) {
            for (int L = 0; L < ALPH; ++L)
                if (L != Lg && (y.green_pos[L] & POSBIT(p))) return TR_INCONSISTENT;
            y.green_pos[Lg] |= POSBIT(p);
            y.yellow_forbid[Lg] &= (uint8_t)~POSBIT(p);
            mCount[Lg]++;
        } else if (fb[p] == FB_YELLOW) {
            y.yellow_forbid[Lg] |= POSBIT(p);
            mCount[Lg]++;
        } else { /* gray */
            y.yellow_forbid[Lg] |= POSBIT(p);
        }
    }

    for (int L = 0; L < ALPH; ++L) {
        int g = gCount[L], m = mCount[L];
        if (m > 0) clamp_counts(&y.minc[L], &y.maxc[L], m, y.maxc[L]); /* min >= m */
        if (g > m) clamp_counts(&y.minc[L], &y.maxc[L], y.minc[L], m); /* max <= m (when some grays) */
    }

    /* sanity: no position claimed by two letters; no green contradicting forbid */
    for (int p = 0; p < WORD_LEN; ++p) {
        int claim = 0;
        for (int L = 0; L < ALPH; ++L) {
            if (y.green_pos[L] & POSBIT(p)) {
                if (y.yellow_forbid[L] & POSBIT(p)) return TR_INCONSISTENT;
                claim++;
            }
        }
        if (claim > 1) return TR_INCONSISTENT;
    }

    wl_normalize(&y);
    if (memcmp(&y, x, sizeof(WLState)) == 0) return TR_NOCHANGE;
    *y_out = y;
    return TR_CHANGED;
}

/* Quick feasibility filter for a target under x (prunes a lot) */
static int word_consistent_with_state(const WLState *x, const char w[WORD_LEN]) {
    for (int p = 0; p < WORD_LEN; ++p) {
        int forced = -1;
        for (int L = 0; L < ALPH; ++L) if (x->green_pos[L] & POSBIT(p)) {
            if (forced != -1 && forced != L) return 0;
            forced = L;
        }
        if (forced != -1 && LIDX(w[p]) != forced) return 0;
        if (x->yellow_forbid[LIDX(w[p])] & POSBIT(p)) return 0;
    }
    uint8_t cnt[ALPH] = {0};
    for (int i = 0; i < WORD_LEN; ++i) cnt[LIDX(w[i])]++;
    for (int L = 0; L < ALPH; ++L) {
        if (cnt[L] < x->minc[L]) return 0;
        if (x->maxc[L] <= 10 && cnt[L] > x->maxc[L]) return 0;
    }
    return 1;
}

/* ===================== Big state table (arena + hash) ===================== */

typedef struct {
    uint64_t *hashes;   /* 0 = empty */
    uint32_t *index;    /* id into arena */
    size_t    cap, size;

    WLState  *arena;
    size_t    n_arena, cap_arena;
} StateTable;

static void st_init(StateTable *st, size_t initial_cap, size_t arena_hint) {
    size_t cap = 1; while (cap < (initial_cap ? initial_cap : 1024)) cap <<= 1;
    st->cap = cap; st->size = 0;
    st->hashes = (uint64_t*)calloc(cap, sizeof(uint64_t));
    st->index  = (uint32_t*)malloc(cap * sizeof(uint32_t));
    assert(st->hashes && st->index);

    st->cap_arena = (arena_hint ? arena_hint : 1024);
    st->arena = (WLState*)malloc(st->cap_arena * sizeof(WLState));
    st->n_arena = 0;
    assert(st->arena);
}

static void st_free(StateTable *st) {
    free(st->hashes); free(st->index); free(st->arena);
    st->hashes=NULL; st->index=NULL; st->arena=NULL;
}

static void st_rehash(StateTable *st) {
    size_t old_cap = st->cap;
    uint64_t *oh = st->hashes; uint32_t *oi = st->index;

    size_t new_cap = old_cap << 1;
    st->hashes = (uint64_t*)calloc(new_cap, sizeof(uint64_t));
    st->index  = (uint32_t*)malloc(new_cap * sizeof(uint32_t));
    assert(st->hashes && st->index);
    st->cap = new_cap;
    st->size = 0;

    size_t mask = new_cap - 1;
    for (size_t b=0; b<old_cap; ++b) {
        uint64_t h = oh[b];
        if (!h) continue;
        uint32_t id = oi[b];
        size_t i = (size_t)h & mask;
        while (st->hashes[i]) i = (i + 1) & mask;
        st->hashes[i] = h;
        st->index[i]  = id;
        st->size++;
    }
    free(oh); free(oi);
}

static int st_equal(const WLState *a, const WLState *b) {
    return memcmp(a, b, sizeof(WLState)) == 0;
}

static uint32_t st_append_arena(StateTable *st, const WLState *s) {
    if (st->n_arena == st->cap_arena) {
        st->cap_arena = st->cap_arena ? st->cap_arena * 2 : 1024;
        st->arena = (WLState*)realloc(st->arena, st->cap_arena * sizeof(WLState));
        assert(st->arena);
    }
    st->arena[st->n_arena] = *s;
    return (uint32_t)(st->n_arena++);
}

/* Insert-or-get; returns id; *was_new=1 if newly inserted */
static uint32_t st_get_or_add(StateTable *st, const WLState *s_in, int *was_new) {
    WLState s = *s_in;
    wl_normalize(&s);

    if ((st->size + 1) * 10 > st->cap * 7) st_rehash(st);
    uint64_t h = wl_hash64(&s);
    size_t mask = st->cap - 1;
    size_t i = (size_t)h & mask;

    while (st->hashes[i]) {
        if (st->hashes[i] == h) {
            uint32_t id = st->index[i];
            if (st_equal(&st->arena[id], &s)) { if (was_new) *was_new = 0; return id; }
        }
        i = (i + 1) & mask;
    }
    uint32_t id = st_append_arena(st, &s);
    st->hashes[i] = h; st->index[i] = id; st->size++;
    if (was_new) *was_new = 1;
    return id;
}
/* ===================== (A) Per-(state,guess) adjacency ===================== */
/* ★ ADD near other small vector helpers */

typedef struct { uint32_t *a; size_t n, cap; } U32Vec;
static void u32_push(U32Vec *v, uint32_t x){
    if (v->n == v->cap) { v->cap = v->cap ? v->cap * 2 : 8; v->a = realloc(v->a, v->cap * sizeof(uint32_t)); }
    v->a[v->n++] = x;
}
static int u32_contains(const U32Vec *v, uint32_t x) {
    for (size_t i=0;i<v->n;++i) if (v->a[i]==x) return 1;
    return 0;
}

/* Global-ish adjacency that grows with #states */
static U32Vec *ADJ = NULL;         /* length = n_states * N_GUESSES */
static size_t  ADJ_LEN = 0;

/* State meta we’ll fill while BFS runs */
static uint8_t *IS_FINAL = NULL;   /* size = n_states */
static int     *DEPTH    = NULL;   /* size = n_states */

/* Ensure arrays sized to (need_states) */
static void ensure_adj(size_t need_states) {
    size_t need = need_states * N_GUESSES;
    if (need > ADJ_LEN) {
        ADJ = realloc(ADJ, need * sizeof(U32Vec));
        for (size_t i = ADJ_LEN; i < need; ++i) { ADJ[i].a = NULL; ADJ[i].n = ADJ[i].cap = 0; }
        ADJ_LEN = need;
    }
}
static void ensure_state_meta(size_t need_states) {
    IS_FINAL = realloc(IS_FINAL, need_states * sizeof(uint8_t));
    DEPTH    = realloc(DEPTH,    need_states * sizeof(int));
    static size_t cur = 0;
    for (; cur < need_states; ++cur) { IS_FINAL[cur] = 0; DEPTH[cur] = -1; }
}

/* Convenience index */
static inline size_t adj_idx(uint32_t sid, size_t gidx) { return (size_t)sid * N_GUESSES + gidx; }

/* ===================== (B) Compute minimax “one-guess-per-state” policy ===================== */
/* value[s] = minimal worst-case remaining depth from s if we must pick a single guess at s.
   policy[s] = chosen guess index, or -1 for finals. */

#define INF_INT 0x3fffffff
static int cmp_depth_desc(const void *a, const void *b) {
    uint32_t ia = *(const uint32_t*)a, ib = *(const uint32_t*)b;
    return DEPTH[ib] - DEPTH[ia]; /* deeper first */
}

static void compute_minimax_policy(uint32_t n_states, int *value, int *policy) {
    for (uint32_t s = 0; s < n_states; ++s) { value[s] = INF_INT; policy[s] = -1; }
    /* finals: zero */
    for (uint32_t s = 0; s < n_states; ++s) if (IS_FINAL[s]) { value[s] = 0; policy[s] = -1; }

    /* process nodes by descending BFS depth (acyclic, since constraints only tighten) */
    uint32_t *order = malloc(n_states * sizeof(uint32_t));
    for (uint32_t i=0;i<n_states;++i) order[i] = i;
    qsort(order, n_states, sizeof(uint32_t), cmp_depth_desc);

    for (uint32_t oi = 0; oi < n_states; ++oi) {
        uint32_t s = order[oi];
        if (IS_FINAL[s]) continue;

        int best_cost = INF_INT, best_g = -1;
        for (size_t g = 0; g < N_GUESSES; ++g) {
            U32Vec *kids = &ADJ[adj_idx(s, g)];
            if (kids->n == 0) continue;

            int worst = 0;
            for (size_t k = 0; k < kids->n; ++k) {
                uint32_t c = kids->a[k];
                if (value[c] >= INF_INT) { worst = INF_INT; break; }
                if (value[c] > worst) worst = value[c];
            }
            if (worst >= INF_INT) continue;

            int cost = 1 + worst;
            if (cost < best_cost) { best_cost = cost; best_g = (int)g; }
        }
        if (best_g != -1) { value[s] = best_cost; policy[s] = best_g; }
    }
    free(order);
}

/* ===================== (C) Build policy spanning tree ===================== */
typedef struct { int parent; int via_guess; } TreeInfo;

static uint32_t build_policy_tree(uint32_t start_id, uint32_t n_states,
                                  const int *policy, TreeInfo *tree_out) {
    for (uint32_t i=0;i<n_states;++i) { tree_out[i].parent = -2; tree_out[i].via_guess = -1; }
    uint32_t *q = malloc(n_states * sizeof(uint32_t)); uint32_t qh=0, qt=0, in_tree=0;

    tree_out[start_id].parent = -1;
    q[qt++] = start_id;

    while (qh < qt) {
        uint32_t s = q[qh++]; in_tree++;
        int g = policy[s];
        if (g < 0) continue; /* finals or dead */

        U32Vec *kids = &ADJ[adj_idx(s, (size_t)g)];
        for (size_t k=0;k<kids->n;++k) {
            uint32_t c = kids->a[k];
            if (tree_out[c].parent == -2) {
                tree_out[c].parent = (int)s;
                tree_out[c].via_guess = g;
                q[qt++] = c;
            }
        }
    }
    free(q);
    return in_tree;
}

/* ===================== (D) Wire into your existing BFS ===================== */
/* ★ FIND bfs_cover_all_answers_debug() and:
   - Track DEPTH/IS_FINAL as states are discovered
   - Record per-(parent,guess)->child edges (unique) */

static size_t bfs_cover_all_answers_debug(void) {
    WLState start = wl_init();

    StateTable st; st_init(&st, 1<<16, 1<<16);
    int was_new = 0;
    uint32_t start_id = st_get_or_add(&st, &start, &was_new);
    assert(was_new == 1);

    ensure_state_meta(st.n_arena);
    IS_FINAL[start_id] = wl_is_final(&st.arena[start_id]);
    DEPTH[start_id] = 0;

    U32Vec cur = {0}, nxt = {0};
    u32_push(&cur, start_id);

    size_t cov_words = (N_ANSWERS + 63) >> 6;
    uint64_t *covered = (uint64_t*)calloc(cov_words, sizeof(uint64_t));
    assert(covered);

    size_t depth = 0;

    fprintf(stderr, "DICT_SIZE=%zu, Answers=%zu, Guesses=%zu\n",
            CFG_DICT_SIZE, N_ANSWERS, N_GUESSES);

    while (cur.n && depth < CFG_MAX_LAYERS && st.n_arena < CFG_CAP_STATES) {
        /* Mark coverage for finals in current fringe */
        size_t finals = 0;
        for (size_t i = 0; i < cur.n; ++i) {
            const WLState *x = &st.arena[cur.a[i]];
            if (!wl_is_final(x)) continue;
            char w[WORD_LEN+1];
            if (wl_final_to_word(x, w)) {
                int idx = word_to_index_answers(w);
                if (idx >= 0) bitset_set(covered, (size_t)idx);
            }
            finals++;
        }

        fprintf(stderr, "Layer %zu: fringe=%zu, finals_in_fringe=%zu, unique_states=%zu\n",
                depth, cur.n, finals, st.n_arena);

        if (bitset_all_set(covered, N_ANSWERS)) {
            fprintf(stderr, "All answers covered by finals in fringe at depth %zu.\n", depth);
            break;
        }

        /* Expand current layer */
        nxt.n = 0;
        for (size_t i = 0; i < cur.n; ++i) {
            uint32_t pid = cur.a[i];
            const WLState *x = &st.arena[pid];
            if (wl_is_final(x)) continue; /* don't expand finals */

            for (size_t ai = 0; ai < N_ANSWERS; ++ai) {
                const char *ans = ANSWERS[ai];
                if (!word_consistent_with_state(x, ans)) continue;

                for (size_t gi = 0; gi < N_GUESSES; ++gi) {
                    const char *g = GUESSES[gi];
                    WLState y; int rc = apply_transition(x, g, ans, &y);
                    if (rc != TR_CHANGED) continue;  /* skip no-ops & inconsistency */

                    ensure_state_meta(st.n_arena + 1);   /* in case next insert grows arena */
                    uint32_t cid = st_get_or_add(&st, &y, &was_new);

                    /* Record child under (pid,gi) with uniqueness */
                    ensure_adj(st.n_arena);
                    U32Vec *bucket = &ADJ[adj_idx(pid, gi)];
                    if (!u32_contains(bucket, cid)) u32_push(bucket, cid);

                    if (was_new) {
                        IS_FINAL[cid] = wl_is_final(&st.arena[cid]);
                        DEPTH[cid]    = (int)depth + 1;   /* first time we see it -> BFS depth */
                        u32_push(&nxt, cid);
                    }
                    if (st.n_arena >= CFG_CAP_STATES) break;
                }
                if (st.n_arena >= CFG_CAP_STATES) break;
            }
            if (st.n_arena >= CFG_CAP_STATES) break;
        }

        /* Next layer */
        free(cur.a); cur = nxt; nxt.a = NULL; nxt.n = nxt.cap = 0;
        depth++;
    }

    fprintf(stderr, "Stopped at depth=%zu, states=%zu (cap=%zu), coverage=%s\n",
            depth, st.n_arena, CFG_CAP_STATES,
            (bitset_all_set(covered, N_ANSWERS) ? "FULL" : "PARTIAL"));

    /* ★ Compute policy (one guess per state) and build its spanning tree */
    int *value  = malloc(st.n_arena * sizeof(int));
    int *policy = malloc(st.n_arena * sizeof(int));
    compute_minimax_policy((uint32_t)st.n_arena, value, policy);

    TreeInfo *tree = malloc(st.n_arena * sizeof(TreeInfo));
    uint32_t covered = build_policy_tree(start_id, (uint32_t)st.n_arena, policy, tree);

    /* Report root’s worst-case */
    if (value[start_id] >= INF_INT) {
        fprintf(stderr, "No valid policy at start (value=INF). Possible incomplete graph.\n");
    } else {
        fprintf(stderr, "Policy worst-case depth from start: %d; tree nodes: %u of %zu\n",
                value[start_id], covered, st.n_arena);
    }

    /* cleanup */
    free(value); free(policy); free(tree);
    free(cur.a); free(nxt.a); free(covered);
    for (size_t i=0;i<ADJ_LEN;++i) free(ADJ[i].a);
    free(ADJ); ADJ=NULL; ADJ_LEN=0;
    free(IS_FINAL); IS_FINAL=NULL;
    free(DEPTH); DEPTH=NULL;

    st_free(&st);
    return depth;
}
/* ===================== BFS over (guess,target) pairs ===================== */

static inline void bitset_set(uint64_t *bits, size_t idx) {
    bits[idx >> 6] |= (uint64_t)1 << (idx & 63);
}
static inline int bitset_all_set(const uint64_t *bits, size_t nbits) {
    size_t words = (nbits + 63) >> 6, full = nbits >> 6;
    for (size_t i=0;i<full;++i) if (~bits[i]) return 0;
    if (nbits & 63) {
        uint64_t m = ((uint64_t)1 << (nbits & 63)) - 1u;
        if ((bits[words-1] & m) != m) return 0;
    }
    return 1;
}

typedef struct { uint32_t *a; size_t n, cap; } U32Vec;
static void u32_push(U32Vec *v, uint32_t x){ if(v->n==v->cap){ v->cap=v->cap? v->cap*2:1024; v->a=realloc(v->a, v->cap*sizeof(uint32_t)); } v->a[v->n++]=x; }

static size_t bfs_cover_all_answers_debug(void) {
    WLState start = wl_init();

    StateTable st; st_init(&st, 1<<16, 1<<16);
    int was_new = 0;
    uint32_t start_id = st_get_or_add(&st, &start, &was_new);
    assert(was_new == 1);

    U32Vec cur = {0}, nxt = {0};
    u32_push(&cur, start_id);

    size_t cov_words = (N_ANSWERS + 63) >> 6;
    uint64_t *covered = (uint64_t*)calloc(cov_words, sizeof(uint64_t));
    assert(covered);

    size_t depth = 0;

    fprintf(stderr, "DICT_SIZE=%zu, Answers=%zu, Guesses=%zu\n",
            CFG_DICT_SIZE, N_ANSWERS, N_GUESSES);

    while (cur.n && depth < CFG_MAX_LAYERS && st.n_arena < CFG_CAP_STATES) {
        /* Mark coverage for finals in current fringe */
        size_t finals = 0;
        for (size_t i = 0; i < cur.n; ++i) {
            const WLState *x = &st.arena[cur.a[i]];
            if (!wl_is_final(x)) continue;
            char w[WORD_LEN+1];
            if (wl_final_to_word(x, w)) {
                int idx = word_to_index_answers(w);
                if (idx >= 0) bitset_set(covered, (size_t)idx);
            }
            finals++;
        }

        fprintf(stderr, "Layer %zu: fringe=%zu, finals_in_fringe=%zu, unique_states=%zu\n",
                depth, cur.n, finals, st.n_arena);

        if (bitset_all_set(covered, N_ANSWERS)) {
            fprintf(stderr, "All answers covered by finals in fringe at depth %zu.\n", depth);
            break;
        }

        /* Expand current layer */
        nxt.n = 0;
        for (size_t i = 0; i < cur.n; ++i) {
            const WLState *x = &st.arena[cur.a[i]];
            if (wl_is_final(x)) continue; /* don't expand finals */

            for (size_t ai = 0; ai < N_ANSWERS; ++ai) {
                const char *ans = ANSWERS[ai];
                if (!word_consistent_with_state(x, ans)) continue;

                for (size_t gi = 0; gi < N_GUESSES; ++gi) {
                    const char *g = GUESSES[gi];
                    WLState y; int rc = apply_transition(x, g, ans, &y);
                    if (rc != TR_CHANGED) continue;  /* skip no-ops & inconsistents */

                    uint32_t id = st_get_or_add(&st, &y, &was_new);
                    if (was_new) u32_push(&nxt, id);

                    if (st.n_arena >= CFG_CAP_STATES) break;
                }
                if (st.n_arena >= CFG_CAP_STATES) break;
            }
            if (st.n_arena >= CFG_CAP_STATES) break;
        }

        /* Next layer */
        free(cur.a); cur = nxt; nxt.a = NULL; nxt.n = nxt.cap = 0;
        depth++;
    }

    fprintf(stderr, "Stopped at depth=%zu, states=%zu (cap=%zu), coverage=%s\n",
            depth, st.n_arena, CFG_CAP_STATES,
            (bitset_all_set(covered, N_ANSWERS) ? "FULL" : "PARTIAL"));

    free(cur.a); free(nxt.a); free(covered);
    st_free(&st);
    return depth;
}

/* ===================== main ===================== */

int main(void) {
    load_env_overrides();

    if (!load_dict_first_n(CFG_DICT_PATH, CFG_DICT_SIZE, &GUESSES, &N_GUESSES)) {
        fprintf(stderr, "Could not load guesses from %s\n", CFG_DICT_PATH);
        return 1;
    }
    /* For this experiment, use same slice for answers. If you want different slices:
       load twice or slice the array. */
    ANSWERS = GUESSES;
    N_ANSWERS = N_GUESSES;

    fprintf(stderr, "Loaded %zu words from %s (using first %zu)\n",
            N_GUESSES, CFG_DICT_PATH, CFG_DICT_SIZE);

    size_t depth = bfs_cover_all_answers_debug();

    free(GUESSES); /* ANSWERS == GUESSES */
    return (int)depth;
}

