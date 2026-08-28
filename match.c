#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct result {
    char guess_letter;
    char color;  // 'G' (green), 'Y' (yellow), 'B' (black)
};

struct result* compare(const char *guess, const char *actual);

int main(int argc, char *argv[]) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s guess actual\n", argv[0]);
        return 1;
    }

    const char *guess = argv[1];
    const char *actual = argv[2];

    if (strlen(guess) != 5 || strlen(actual) != 5) {
        fprintf(stderr, "Both words must be exactly 5 letters long.\n");
        return 1;
    }

    struct result *res = compare(guess, actual);
    for (int i = 0; i < 5; i++) {
        switch (res[i].color) {
            case 'G':
                printf("\033[1;30;42m %c \033[0m", res[i].guess_letter); // Black text, green background
                break;
            case 'Y':
                printf("\033[1;30;43m %c \033[0m", res[i].guess_letter); // Black text, yellow background
                break;
            case 'B':
            default:
                printf("\033[1;37;100m %c \033[0m", res[i].guess_letter); // White text, gray background
                break;
        }
    }
    printf("\n");

    free(res);
    return 0;
}

struct result* compare(const char *guess, const char *actual) {
    struct result *results = calloc(5, sizeof(struct result));
    char guess_copy[6], actual_copy[6];

    strncpy(guess_copy, guess, 6);
    strncpy(actual_copy, actual, 6);

    for (int i = 0; i < 5; i++) {
        results[i].guess_letter = guess_copy[i];
        results[i].color = 'B';
    }

    // First pass: green
    for (int i = 0; i < 5; i++) {
        if (guess_copy[i] == actual_copy[i]) {
            results[i].color = 'G';
            guess_copy[i] = actual_copy[i] = 0;
        }
    }

    // Second pass: yellow
    for (int i = 0; i < 5; i++) {
        if (guess_copy[i] != 0) {
            for (int j = 0; j < 5; j++) {
                if (guess_copy[i] == actual_copy[j]) {
                    results[i].color = 'Y';
                    actual_copy[j] = 0;
                    break;
                }
            }
        }
    }

    return results;
}

