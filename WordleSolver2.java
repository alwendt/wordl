// WordleSolver.java
// Faithful port of the C Wordle solver to Java 8.
// This maintains the same program structure: interning, feedback cache, file loading, and interactive guessing.

import java.io.*;
import java.util.*;

public class WordleSolver {
    static final int WORDLEN = 5;
    static final int MAXWORDS = 5000;

    static List<String> possibleWords = new ArrayList<>();
    static List<String> allWords = new ArrayList<>();
    static String[][] feedbackCache; // [guessIndex][actualIndex] = feedback string (like "GYBBG")

    // Interning table (in C was custom hash); here use HashMap
    static Map<String,String> internTable = new HashMap<>();

    static String intern(String s) {
        String got = internTable.get(s);
        if (got != null) return got;
        internTable.put(s, s);
        return s;
    }

    // Load all 5-letter lowercase words from file
    static List<String> loadWords(String filename) throws IOException {
        List<String> words = new ArrayList<>();
        try (BufferedReader br = new BufferedReader(new FileReader(filename))) {
            String line;
            while ((line = br.readLine()) != null) {
                line = line.trim();
                if (line.length() == WORDLEN && line.matches("[a-z]+")) {
                    words.add(intern(line));
                }
            }
        }
        return words;
    }

    // Compute feedback string for guess vs actual
    static String getFeedback(String guess, String actual) {
        char[] fb = new char[WORDLEN];
        char[] g = guess.toCharArray();
        char[] a = actual.toCharArray();
        int[] remain = new int[26];

        // Pass1: greens and count
        for (int i=0;i<WORDLEN;i++) {
            if (g[i] == a[i]) {
                fb[i] = 'G';
            } else {
                fb[i] = '?';
                remain[a[i]-'a']++;
            }
        }
        // Pass2: yellows and blacks
        for (int i=0;i<WORDLEN;i++) {
            if (fb[i] == 'G') continue;
            int idx = g[i]-'a';
            if (idx>=0 && idx<26 && remain[idx]>0) {
                fb[i] = 'Y';
                remain[idx]--;
            } else {
                fb[i] = 'B';
            }
        }
        return new String(fb);
    }

    static String cachedFeedback(int gi, int ai) {
        if (feedbackCache[gi][ai] == null) {
            feedbackCache[gi][ai] = getFeedback(allWords.get(gi), allWords.get(ai));
        }
        return feedbackCache[gi][ai];
    }

    // Filter possibleWords based on guess and feedback
    static void filterWords(String guess, String feedback) {
        List<String> newList = new ArrayList<>();
        int gi = allWords.indexOf(guess);
        for (String cand : possibleWords) {
            int ai = allWords.indexOf(cand);
            if (cachedFeedback(gi, ai).equals(feedback)) {
                newList.add(cand);
            }
        }
        possibleWords = newList;
    }

    // Compute minimax worst bucket size for a guess
    static int minimaxScore(String guess) {
        int gi = allWords.indexOf(guess);
        Map<String,Integer> buckets = new HashMap<>();
        for (String cand : possibleWords) {
            int ai = allWords.indexOf(cand);
            String fb = cachedFeedback(gi, ai);
            buckets.put(fb, buckets.getOrDefault(fb,0)+1);
        }
        int worst=0;
        for (int v : buckets.values()) if (v>worst) worst=v;
        return worst;
    }

    // Rank guesses by minimax score
    static List<String> rankGuesses() {
        List<String> guesses = allWords;
        List<String> sorted = new ArrayList<>(guesses);
        sorted.sort(Comparator.comparingInt(WordleSolver::minimaxScore));
        return sorted;
    }

    public static void main(String[] args) throws Exception {
        if (args.length < 1) {
            System.err.println("Usage: java WordleSolver wordlist.txt [answers.txt]");
            return;
        }
        String allFile = args[0];
        allWords = loadWords(allFile);
        if (args.length>=2) {
            possibleWords = loadWords(args[1]);
        } else {
            possibleWords = new ArrayList<>(allWords);
        }
        feedbackCache = new String[allWords.size()][allWords.size()];

        BufferedReader in = new BufferedReader(new InputStreamReader(System.in));
        int step=1;
        while (possibleWords.size()>1) {
            System.out.println("Step "+step+" candidates="+possibleWords.size());
            List<String> ranking = rankGuesses();
            System.out.println("Top suggestions: "+ranking.subList(0, Math.min(10, ranking.size())));
            String guess = ranking.get(0);
            System.out.print("Enter feedback for "+guess+" (G/Y/B string): ");
            String fb = in.readLine();
            if (fb==null) break;
            fb = fb.trim().toUpperCase();
            filterWords(guess, fb);
            step++;
        }
        if (possibleWords.size()==1) {
            System.out.println("Answer: "+possibleWords.get(0));
        } else {
            System.out.println("No candidates remain.");
        }
    }
}
