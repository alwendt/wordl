#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

#define WORDLEN 5
#define MAXWORDS 5000

const char *possible_words[MAXWORDS];
int possible_word_count = 0;

const char *all_words[MAXWORDS];
int all_word_count = 0;

char feedback_cache[MAXWORDS][MAXWORDS][WORDLEN + 1];

// --- NEW: maintain a small top-10 list (no other algorithm changes) ---
#define TOPK 10
typedef struct {
    const char *word;
    int score;   // worst-case bucket size
} TopK;

static void topk_init(TopK t[TOPK]) {
    for (int i = 0; i < TOPK; i++) { t[i].word = NULL; t[i].score = 0x3fffffff; }
}

static void topk_consider(TopK t[TOPK], const char *w, int s) {
    // quick reject if list is full and s is not better than the last
    if (t[TOPK-1].word && s > t[TOPK-1].score) return;
    // find insertion point (ascending by score, then lexicographic)
    int pos = TOPK - 1;
    while (pos > 0) {
        if (!t[pos-1].word) { pos--; continue; }
        if (s < t[pos-1].score) pos--;
        else if (s == t[pos-1].score && strcmp(w, t[pos-1].word) < 0) pos--;
        else break;
    }
    // shift down
    for (int j = TOPK - 1; j > pos; j--) t[j] = t[j-1];
    t[pos].word = w;
    t[pos].score = s;
}



#define HASH_SIZE 8191  // Prime number for better distribution

typedef struct Entry {
    char *word;
    struct Entry *next;
} Entry;

Entry *intern_table[HASH_SIZE] = {0};

// Rotate-add hash
unsigned hash_word(const char *s) {
    unsigned h = 0;
    while (*s) {
        h = (h << 5 | h >> 27) + (unsigned char)*s++;
    }
    return h % HASH_SIZE;
}

const char* intern(const char *s) {
    unsigned h = hash_word(s);
    for (Entry *e = intern_table[h]; e; e = e->next) {
        if (strcmp(e->word, s) == 0) return e->word;
    }
    Entry *new_entry = malloc(sizeof(Entry));
    new_entry->word = strdup(s);
    new_entry->next = intern_table[h];
    intern_table[h] = new_entry;
    return new_entry->word;
}


// Forward declaration
void get_feedback(const char *guess, const char *actual, char *feedback);

// Read all 5-letter lowercase words from file
void load_words(const char *filename) {
    FILE *file = fopen(filename, "r");
    if (!file) {
        perror("Failed to open word list");
        exit(1);
    }

    char buffer[100];
    while (fgets(buffer, sizeof(buffer), file)) {
        size_t len = strlen(buffer);
        if (buffer[len - 1] == '\n') buffer[len - 1] = '\0';
        if (strlen(buffer) == WORDLEN) {
            int valid = 1;
            for (int i = 0; i < WORDLEN; i++) {
                if (!islower(buffer[i])) {
                    valid = 0;
                    break;
                }
            }
            if (valid) {
		const char *interned = intern(buffer);
		if (all_word_count < MAXWORDS) all_words[all_word_count++] = interned;
		if (possible_word_count < MAXWORDS) possible_words[possible_word_count++] = interned;
	    }
        }
    }
    fclose(file);

    // Precompute feedback cache
    for (int i = 0; i < all_word_count; i++) {
        for (int j = 0; j < all_word_count; j++) {
            get_feedback(all_words[i], all_words[j], feedback_cache[i][j]);
        }
    }
}

// Generate feedback string for guess vs actual
void get_feedback(const char *guess, const char *actual, char *feedback) {
    char guess_copy[WORDLEN + 1];
    char actual_copy[WORDLEN + 1];
    strncpy(guess_copy, guess, WORDLEN + 1);
    strncpy(actual_copy, actual, WORDLEN + 1);

    for (int i = 0; i < WORDLEN; i++) feedback[i] = 'B';
    feedback[WORDLEN] = '\0';

    // Green pass
    for (int i = 0; i < WORDLEN; i++) {
        if (guess_copy[i] == actual_copy[i]) {
            feedback[i] = 'G';
            guess_copy[i] = actual_copy[i] = '_';
        }
    }

    // Yellow pass
    for (int i = 0; i < WORDLEN; i++) {
        if (feedback[i] == 'B') {
            for (int j = 0; j < WORDLEN; j++) {
                if (guess_copy[i] == actual_copy[j]) {
                    feedback[i] = 'Y';
                    actual_copy[j] = '_';
                    break;
                }
            }
        }
    }
}

// Eliminate incompatible words based on feedback
// We made this guess and got this feedback.  Does that disqualify this word?

int is_candidate(const char *word, const char *guess, const char *feedback) {
    int i;
    int present[26] = {0};         // letter counts in candidate word
    int min_occurrences[26] = {0}; // minimum required for each letter
    int max_occurrences[26];       // maximum allowed for each letter
    int black_count[26] = {0};     // really just a true/false

    for (i = 0; i < 26; i++) max_occurrences[i] = 100; // default to "no upper bound"

    // Count letter occurrences in the candidate word
    for (i = 0; i < WORDLEN; i++) {
        char wc = toupper(word[i]);
        if (wc < 'A' || wc > 'Z') return 0;
        present[wc - 'A']++;
    }

    // First pass: position-based filtering (G and Y)
    for (i = 0; i < WORDLEN; i++) {
        char g = toupper(guess[i]);
        char w = toupper(word[i]);
        char f = feedback[i];
        int idx = g - 'A';

        if (f == 'G') {
            if (g != w) return 0;
            min_occurrences[idx]++;
        } else if (f == 'Y') {
            if (g == w) return 0; // yellow can't be in same position
            if (present[idx] == 0) return 0;
            min_occurrences[idx]++;
        } else {
            black_count[idx] = 1;
        }
    }

    // Try to determine max occurrences for each letter.
    // If there's a Yellow or Green X and a black X in the feedback, that means the
    // target word has exactly one X.
    for (i = 0; i < 26; i++) {
        // if there are any blacks, we've maxed out the # of allowed occurrences.
        if (black_count[i]) {
            max_occurrences[i] = min_occurrences[i];
        }
        // if only G/Y → max_occurrences[i] remains "unbounded" (100)
    }

    // Final check: per-letter bounds
    for (i = 0; i < 26; i++) {
        if (present[i] < min_occurrences[i]) return 0;
        if (present[i] > max_occurrences[i]) return 0;
    }

    return 1;
}


void narrow_word_list(const char *guess, const char *feedback) {
    char guess_copy[WORDLEN + 1];
    strncpy(guess_copy, guess, WORDLEN);
    guess_copy[WORDLEN] = '\0'; // ensure null termination

    int new_count = 0;
    for (int i = 0; i < possible_word_count; i++) {
        if (is_candidate(possible_words[i], guess_copy, feedback)) {
            possible_words[new_count++] = possible_words[i];
        } else {
            printf("rejecting '%s' for guess '%s' and feedback '%s'\n",
                   possible_words[i], guess_copy, feedback);
        }
    }
    possible_word_count = new_count;
}

/*
int index_of_word(const char *word, const char **dict, int size) {
    for (int i = 0; i < size; i++) {
        if (word == dict[i]) return i;
    }
    return -1;
}
*/

int index_of_word(const char *word, const char **dict, int size) {
    int low = 0, high = size - 1;

    while (low <= high) {
        int mid = (low + high) / 2;
        int cmp = strcmp(word, dict[mid]);

        if (cmp == 0) {
            return mid;  // found exact match
        } else if (cmp < 0) {
            high = mid - 1;  // search left half
        } else {
            low = mid + 1;   // search right half
        }
    }
    return -1;  // not found
}

// Minimax scoring over candidate answers, guesses can be from all_words
int compute_worst_case(const char *guess, int current_best) {
    int max_bucket = 0;
    int guess_index = index_of_word(guess, all_words, all_word_count);
    if (guess_index < 0) {
        fprintf(stderr, "Guess not found in dictionary: %s\n", guess);
        exit(1);
    }

    for (int i = 0; i < possible_word_count; i++) {
        int answer_index = index_of_word(possible_words[i], all_words, all_word_count);
        if (answer_index < 0) continue;
        char *feedback = feedback_cache[guess_index][answer_index];

        int count = 0;
        for (int j = 0; j < possible_word_count; j++) {
            if (is_candidate(possible_words[j], guess, feedback)) count++;
        }
        if (count > max_bucket) {
            max_bucket = count;
            printf("  Found a worser case: %s vs %s => %s leaves %d possibilities\n",
                   guess, possible_words[i], feedback, count);
            if (max_bucket >= current_best) {
                // Early abort
                // This worst case is worse than the best worst case and theres
                // no need to figure out exactly how much worse.
                return max_bucket;
            }
        }
    }
    return max_bucket;
}

static TopK topk[TOPK];

const char* choose_best_guess(int turn_number) {
    /*
    if (turn_number == 0) {
        printf("Best initial guess: aloes (precomputed)\n");
        return "aloes";
    }
    */

    int best_score = possible_word_count + 1;
    const char *best_word = NULL;

    topk_init(topk);

    // Try candidate words first
    for (int i = 0; i < possible_word_count; i++) {
        const char *guess = possible_words[i];
        int s = compute_worst_case(guess, best_score);
        printf("Guess: %-5s -> Worst case: %d\n", guess, s);
        topk_consider(topk, guess, s);

        if (s < best_score) {
            best_score = s;
            best_word = guess;
        }
    }

    // Then fallback to all words
    for (int i = 0; i < all_word_count; i++) {
        const char *guess = all_words[i];
        int in_remaining = 0;
        for (int j = 0; j < possible_word_count; j++) {
            if (strcmp(guess, possible_words[j]) == 0) {
                in_remaining = 1;
                break;
            }
        }
        if (in_remaining) continue;

        int s = compute_worst_case(guess, best_score);
        printf("Guess: %-5s -> Worst case: %d\n", guess, s);

        if (s < best_score) {
            best_score = s;
            best_word = guess;
        }
    }

    printf("Best guess: %s with worst-case bucket size %d\n", best_word, best_score);
    return best_word;
}



/* Build the subset of candidates that produce the given feedback string fb for first guess gi. */
static int build_subset_for_feedback(int gi,
                                     const char *fb,                  /* "GYBBG" */
                                     const char *const *cand, int C,  /* current candidates */
                                     const char **out)                /* output pointers */
{
    int outN = 0;
    char tmp[WORDLEN+1];
    for (int i = 0; i < C; i++) {
        const char *w = cand[i];
        /* find index of w in all_words; if you already have indices, use those instead */
        int ai = index_of_word(w, all_words, all_word_count);
        /* Use your existing cache if you prefer; computing fresh is fine for correctness */
        get_feedback(all_words[gi], all_words[ai], tmp);
        if (strncmp(tmp, fb, WORDLEN) == 0) out[outN++] = w;
    }
    return outN;
}

/* Worst-case bucket size for 'guess' evaluated only over 'cand' (C items),
   using YOUR existing feedback function (string compare bucketization). */
static int worst_case_over_subset(const char *guess,
                                  const char *const *cand, int C,
                                  int cutoff)
{
    int gi = index_of_word(guess, all_words, all_word_count);
    /* up to 243 unique feedbacks; store as strings + counts (no base-3 encoding) */
    char keys[243][WORDLEN+1];
    int  counts[243];
    int  nkeys = 0, worst = 0;
    char fb[WORDLEN+1];

    for (int i = 0; i < C; i++) {
        int ai = index_of_word(cand[i], all_words, all_word_count);
        get_feedback(all_words[gi], all_words[ai], fb);

        /* find or add bucket */
        int k = 0;
        for (; k < nkeys; k++) if (strncmp(keys[k], fb, WORDLEN) == 0) break;
        if (k == nkeys) { memcpy(keys[nkeys], fb, WORDLEN+1); counts[nkeys++] = 0; }
        int m = ++counts[k];

        if (m > worst) {
            worst = m;
            if (worst >= cutoff) return worst; /* early-out against caller’s cutoff */
        }
    }
    return worst;
}

/* Given a subset cand' (C'), find the best second guess by your SAME 1-ply metric:
   min over g2 in cand' of worst_case_over_subset(g2, cand', C').
   Returns the worst-case size AFTER the second guess (i.e., the 1-ply score on the subset). */
static int best_second_guess_score(const char *const *cand, int C, int cutoff)
{
    int best = INT_MAX;
    for (int i = 0; i < all_word_count; i++) {                 // <— key change
        int s = worst_case_over_subset(all_words[i], cand, C, best);
        if (s < best) {
            best = s;
            if (best <= cutoff) return best;                   // early win
        }
    }
    return best;
}

/* Depth-2 value for a FIRST guess X:
   For each feedback f produced by X on the CURRENT candidate set,
     build subset S_f,
     choose the best second guess for S_f (by the same 1-ply rule),
   take the MAX over f. */
static int depth2_score_for_first_guess(const char *x,
                                        const char *const *cand, int C,
                                        int global_cutoff)
{
    int gi = index_of_word(x, all_words, all_word_count);

    /* enumerate distinct feedbacks actually produced by x */
    char seen_fb[243][WORDLEN+1];
    int  nfb = 0, worst2 = 0;
    char fb[WORDLEN+1];

    for (int i = 0; i < C; i++) {
        int ai = index_of_word(cand[i], all_words, all_word_count);
        get_feedback(all_words[gi], all_words[ai], fb);

        int k = 0;
        for (; k < nfb; k++) if (strncmp(seen_fb[k], fb, WORDLEN) == 0) break;
        if (k == nfb) { memcpy(seen_fb[nfb], fb, WORDLEN+1); nfb++; }
    }

    /* reuse a scratch array to avoid mallocs */
    const char *subset[MAXWORDS];

    for (int k = 0; k < nfb; k++) {
        int subN = build_subset_for_feedback(gi, seen_fb[k], cand, C, subset);
        if (subN == 0) continue; /* shouldn't happen, but safe */

        int best2 = best_second_guess_score(subset, subN, INT_MAX);
        if (best2 > worst2) {
            worst2 = best2;
            if (worst2 >= global_cutoff) return worst2; /* early-out vs current best X */
        }
    }
    return worst2;
}
int main() {
    load_words("/usr/share/dict/words");
    printf("Loaded %d candidate words.\n", possible_word_count);

    int turn = 0;
    while (1) {
        const char *default_guess = choose_best_guess(turn++);
        if (!default_guess) {
            printf("No valid guesses left.\n");
            break;
        }

	printf("Top %d suggestions (minimax worst-case):\n", TOPK);
	for (int i = 0; i < TOPK && topk[i].word; i++) {
	    printf("  %2d. %-10s worst=%d\n", i + 1, topk[i].word, topk[i].score);
	}

	/* After you’ve populated and printed your Top 10 (topk[...]): */
	printf("Depth-2 (beam = %d) worst-case (choose best second guess per feedback):\n", TOPK);
	int global_best_d2 = INT_MAX; /* lets us early-cut bad first moves */
	for (int i = 0; i < TOPK && topk[i].word; i++) {
	    int d2 = depth2_score_for_first_guess(topk[i].word,
						  possible_words, possible_word_count,
						  global_best_d2);
	    printf("  %2d. %-10s depth2_worst=%d\n", i + 1, topk[i].word, d2);
	    if (d2 < global_best_d2) global_best_d2 = d2;
	}

        printf("Try: %s\n", default_guess);

        // Allow user to enter their chosen guess (or press Enter to use #1)
        char guessbuf[128];
        printf("Enter your chosen guess (press Enter to use \"%s\"): ", default_guess);
        if (!fgets(guessbuf, sizeof(guessbuf), stdin)) break;
        size_t glen = strlen(guessbuf);
        if (glen && guessbuf[glen-1] == '\n') guessbuf[--glen] = 0;
        const char *guess = default_guess;
        if (glen > 0) {
            for (size_t i = 0; i < glen; i++) guessbuf[i] = (char)tolower((unsigned char)guessbuf[i]);
            if (glen == WORDLEN) {
                int idx = index_of_word(guessbuf, all_words, all_word_count);
                if (idx >= 0) guess = all_words[idx];
                else printf("Warning: \"%s\" not found in dictionary; keeping \"%s\".\n", guessbuf, default_guess);
            } else {
                printf("Warning: guess must be %d letters; keeping \"%s\".\n", WORDLEN, default_guess);
            }
        }

        char feedback[WORDLEN + 2];
        printf("Enter feedback (G/Y/B): ");
        if (!fgets(feedback, sizeof(feedback), stdin)) break;
        if (strlen(feedback) < WORDLEN) {
            printf("Invalid feedback.\n");
            continue;
        }

        narrow_word_list(guess, feedback);

        if (possible_word_count == 1) {
            printf("The answer is: %s\n", possible_words[0]);
            break;
        } else if (possible_word_count == 0) {
            printf("No matches left.\n");
            break;
        }
    }
    return 0;
}
