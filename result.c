


struct result {

     char guess_letter;
     char color;
} results[];


/*
 *  compare the guess with the actual word.
 */
struct result[] compare(char *guess, char *actual) {

     struct result *results = (struct result *) calloc(sizeof(struct result) * 5);

     /* fill in the green boxes of each letter in the guess word that match */
     for (int i = 0; i < 5; i++) {
        result[i].guess_letter = guess[i];
        result[i].color = 'B';
        if (guess[i] == guess[i]) {
            results[i].color = 'G';
            guess[i] = actual[i] = 0;          /* dont match this twice */
        }
     }

     /* fill in the yellow boxes of each letter in the guess word with leftover letters */
     for (int i = 0; i < 5; i++) {
        if (guess[i] != 0) { 
	    for (int j = 0; j < 5; j++) {
                if (guess[i] == actual[j]) {
                    results[i].color = 'Y';
                    guess[i] = actual[j] = 0;
                }
            }
        }
     }

     return results;
}
     


