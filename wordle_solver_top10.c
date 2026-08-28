#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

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

static int topk_cutoff_score(TopK t[TOPK]) {
    return t[TOPK-1].word ? t[TOPK-1].score : 0x3fffffff;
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
int feedback_code(const char *feedback) {
    int code = 0;
    for (int i = 0; i < WORDLEN; i++) {
        int digit = 0;
        if (feedback[i] == 'Y') digit = 1;
        else if (feedback[i] == 'G') digit = 2;
        code = code * 3 + digit;
    }
    return code;
}

/**
 * If I guess this word, I will get one of 3^5 = 243 possible GYB feedbacks.
 * Each feedback will eliminate some words, leaving a set of possible
 * words.
 * Find the feedback that leaves the largest number of possible words
 * because that's the worst case.  Often that would be BBBBB and the
 * set of words that share no letters in common with the guess.
 * Return the number of words in the largest set.
 * Don't bother counting above the cutoff_score, just return the
 * cutoff_score if the count exceeds it.
 */

int compute_worst_case(const char *guess, int cutoff_score) {
    int max_bucket = 0;
    int guess_index = index_of_word(guess, all_words, all_word_count);
    if (guess_index < 0) {
        fprintf(stderr, "Guess not found in dictionary: %s\n", guess);
        exit(1);
    }

    int buckets[243] = {0};
    const char *bucket_word[243] = {0};
    const char *bucket_feedback[243] = {0};
    for (int i = 0; i < possible_word_count; i++) {
        int answer_index = index_of_word(possible_words[i], all_words, all_word_count);
        if (answer_index < 0) continue;
        char *feedback = feedback_cache[guess_index][answer_index];
        int code = feedback_code(feedback);
        buckets[code]++;
        if (!bucket_word[code]) {
            bucket_word[code] = possible_words[i];
            bucket_feedback[code] = feedback;
        }
        if (buckets[code] > cutoff_score) {
            printf("  Found a worser case: %s vs %s => %s leaves %d possibilities\n",
                   guess, bucket_word[code], bucket_feedback[code], buckets[code]);
            return buckets[code];
        }
    }

    for (int code = 0; code < 243; code++) {
        int count = buckets[code];
        if (count > max_bucket) {
            max_bucket = count;
            printf("  Found a worser case: %s vs %s => %s leaves %d possibilities\n",
                   guess, bucket_word[code], bucket_feedback[code], count);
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
        int s = compute_worst_case(guess, topk_cutoff_score(topk));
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

        int s = compute_worst_case(guess, topk_cutoff_score(topk));
        printf("Guess: %-5s -> Worst case: %d\n", guess, s);
        topk_consider(topk, guess, s);

        if (s < best_score) {
            best_score = s;
            best_word = guess;
        }
    }

    printf("Best guess: %s with worst-case bucket size %d\n", best_word, best_score);
    return best_word;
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
