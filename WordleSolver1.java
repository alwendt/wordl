// WordleSolver.java
// Single-file Java 8 CLI Wordle solver (minimax), conceptually ported from a C implementation.
// Usage:
//   javac WordleSolver.java
//   java WordleSolver <words.txt> [--answers answers.txt] [--hard] [--first GUESS] [--top N] [--strategy minimax|entropy] [--interactive]
//
// See header in previous version for detailed notes.
import java.io.*;
import java.util.*;

public class WordleSolver {

    private static final int WORDLEN = 5;
    private static final int MAX_PATTERNS = 243; // 3^5
    private static final String HELP =
        "Usage: java WordleSolver <words.txt> [--answers answers.txt] [--hard] [--first GUESS] [--top N] [--strategy minimax|entropy] [--interactive]\\n" +
        "  <words.txt>         newline-separated allowed guess words (5-letter lowercase).\\n" +
        "  --answers FILE      optional file of possible solutions (subset).\\n" +
        "  --hard              only guess from the remaining candidates (hard mode).\\n" +
        "  --first GUESS       force first guess.\\n" +
        "  --top N             show top N suggestions (default 5).\\n" +
        "  --strategy STR      'minimax' (default) or 'entropy'.\\n" +
        "  --interactive       interactive session: enter feedback like GYBBG after each guess.\\n";

    // Words data
    private List<String> allWords = new ArrayList<>();
    private List<String> candidates = new ArrayList<>(); // possible solutions
    private Map<String, Integer> indexByWord = new HashMap<>(); // index in allWords

    // Feedback cache: one-dimensional array cache[i * N + j] gives code for feedback(allWords[i], allWords[j]).
    // Value is 0 (no entry yet) or [1..243] for code+1.
    private byte[] feedbackCache;
    private int N; // number of allWords

    // Options
    private boolean hardMode = false;
    private int topN = 5;
    private String firstGuess = null;
    private Strategy strategy = Strategy.MINIMAX;
    private boolean interactive = false;

    enum Strategy { MINIMAX, ENTROPY }

    public static void main(String[] args) throws Exception {
        if (args.length == 0) {
            System.out.print(HELP);
            return;
        }
        WordleSolver solver = new WordleSolver();
        solver.run(args);
    }

    private void run(String[] args) throws Exception {
        // Parse args
        String guessFile = null;
        String answersFile = null;

        for (int i = 0; i < args.length; i++) {
            String a = args[i];
            if (a.startsWith("--")) {
                if ("--answers".equals(a)) {
                    if (i + 1 >= args.length) die("Missing file after --answers");
                    answersFile = args[++i];
                } else if ("--hard".equals(a)) {
                    hardMode = true;
                } else if ("--first".equals(a)) {
                    if (i + 1 >= args.length) die("Missing GUESS after --first");
                    firstGuess = args[++i].toLowerCase(Locale.ROOT);
                } else if ("--top".equals(a)) {
                    if (i + 1 >= args.length) die("Missing N after --top");
                    topN = Math.max(1, Integer.parseInt(args[++i]));
                } else if ("--strategy".equals(a)) {
                    if (i + 1 >= args.length) die("Missing strategy after --strategy");
                    String s = args[++i].toLowerCase(Locale.ROOT);
                    if ("minimax".equals(s)) strategy = Strategy.MINIMAX;
                    else if ("entropy".equals(s)) strategy = Strategy.ENTROPY;
                    else die("Unknown strategy: " + s);
                } else if ("--interactive".equals(a)) {
                    interactive = true;
                } else if ("--help".equals(a) || "-h".equals(a)) {
                    System.out.print(HELP);
                    return;
                } else {
                    die("Unknown option: " + a);
                }
            } else if (guessFile == null) {
                guessFile = a;
            } else {
                die("Unexpected argument: " + a);
            }
        }
        if (guessFile == null) die("Missing <words.txt>.\\n\\n" + HELP);

        // Load words
        allWords = loadWords(guessFile);
        if (allWords.isEmpty()) die("No words loaded from: " + guessFile);

        // Build index map
        for (int i = 0; i < allWords.size(); i++) {
            indexByWord.put(allWords.get(i), i);
        }

        // Candidates: use answers file if provided, else allWords
        if (answersFile != null) {
            candidates = loadWords(answersFile);
            validateSubset(candidates, indexByWord, answersFile);
        } else {
            candidates = new ArrayList<>(allWords);
        }

        N = allWords.size();
        // Allocate feedback cache: N*N bytes. We'll initialize lazily per (i,j) when needed, and store code+1 to keep 0 as "unset".
        long size = (long) N * (long) N;
        if (size > Integer.MAX_VALUE) die("Too many words for cache: " + N);
        feedbackCache = new byte[(int) size]; // default 0 means "unset"; stored value is (code+1).

        // If first guess forced but not present, reject
        if (firstGuess != null && !indexByWord.containsKey(firstGuess)) {
            die("Forced first guess not found in word list: " + firstGuess);
        }

        if (interactive) {
            runInteractive();
        } else {
            // One-shot recommendation (initial state)
            List<ScoredGuess> ranking = rankGuesses(currentGuessPool());
            printTop(ranking, topN);
        }
    }

    private static void die(String msg) {
        System.err.println(msg);
        System.exit(1);
    }

    private static List<String> loadWords(String file) throws IOException {
        List<String> out = new ArrayList<>();
        try (BufferedReader br = new BufferedReader(new FileReader(file))) {
            String line;
            while ((line = br.readLine()) != null) {
                line = line.trim();
                if (line.isEmpty()) continue;
                if (line.length() != WORDLEN) continue;
                String w = line.toLowerCase(Locale.ROOT);
                // validate letters
                boolean ok = true;
                for (int i = 0; i < WORDLEN; i++) {
                    char c = w.charAt(i);
                    if (c < 'a' || c > 'z') { ok = false; break; }
                }
                if (ok) out.add(w);
            }
        }
        return out;
    }

    private static void validateSubset(List<String> words, Map<String,Integer> indexByWord, String source) {
        for (String w : words) {
            if (!indexByWord.containsKey(w)) {
                die("answers file contains word not in guess list (" + source + "): " + w);
            }
        }
    }

    // Interactive loop
    private void runInteractive() throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in));
        int step = 1;
        String forced = firstGuess;

        while (true) {
            if (candidates.isEmpty()) {
                System.out.println("No candidates remain. Check your feedback or word lists.");
                return;
            }
            if (candidates.size() == 1) {
                System.out.println("Answer: " + candidates.get(0));
                return;
            }

            String guess;
            if (forced != null) {
                guess = forced;
                forced = null; // only force once
            } else {
                List<ScoredGuess> ranking = rankGuesses(currentGuessPool());
                printTop(ranking, topN);
                guess = ranking.get(0).word;
            }

            System.out.printf("Step %d — Guess: %s%n", step++, guess);
            System.out.print("Enter feedback for " + guess + " (e.g., GYBBG / gybbg / 20100, where G=2,Y=1,B=0): ");
            String fbLine = in.readLine();
            if (fbLine == null) return;
            fbLine = fbLine.trim();
            if (fbLine.isEmpty()) { System.out.println("Empty input — exiting."); return; }

            int code = parseFeedback(fbLine);
            if (code < 0) {
                System.out.println("Invalid feedback format. Try again.");
                continue;
            }

            // Filter candidates to those that would yield the same feedback for this guess
            List<String> next = new ArrayList<>();
            int gi = indexByWord.get(guess);
            for (String cand : candidates) {
                int ai = indexByWord.get(cand);
                if (getFeedbackCode(gi, ai) == code) next.add(cand);
            }
            candidates = next;
            System.out.println("Remaining candidates: " + candidates.size());
        }
    }

    // Determine pool of guesses for the current step
    private List<String> currentGuessPool() {
        if (hardMode) return candidates;
        return allWords;
    }

    // Ranking guesses according to chosen strategy (fully sorted result)
    private List<ScoredGuess> rankGuesses(List<String> guessPool) {
        int C = candidates.size();
        if (C == 0) return Collections.emptyList();

        int[] candIdx = new int[C];
        for (int i = 0; i < C; i++) candIdx[i] = indexByWord.get(candidates.get(i));

        List<ScoredGuess> out = new ArrayList<>(guessPool.size());

        if (strategy == Strategy.MINIMAX) {
            for (String g : guessPool) {
                Integer giObj = indexByWord.get(g);
                if (giObj == null) continue;
                int gi = giObj;
                int worst = minimaxWorstBucket(gi, candIdx);
                int tieBias = indexInCandidates(g) >= 0 ? 0 : 1;
                out.add(new ScoredGuess(g, worst, tieBias, false));
            }
            sortMinimax(out);
        } else { // ENTROPY
            for (String g : guessPool) {
                Integer giObj = indexByWord.get(g);
                if (giObj == null) continue;
                int gi = giObj;
                double ent = entropyScore(gi, candIdx);
                int tieBias = indexInCandidates(g) >= 0 ? 0 : 1;
                out.add(new ScoredGuess(g, ent, tieBias, true));
            }
            sortEntropy(out);
        }
        return out;
    }

    private int indexInCandidates(String w) {
        // linear is fine here since it's only a tie-break; we can speed up by a set if desired
        for (int i = 0; i < candidates.size(); i++) if (candidates.get(i).equals(w)) return i;
        return -1;
    }

    private void printTop(List<ScoredGuess> ranking, int k) {
        if (ranking.isEmpty()) {
            System.out.println("No ranking available (no candidates).");
            return;
        }
        System.out.println((strategy == Strategy.MINIMAX ? "Minimax" : "Entropy") + " suggestions:");
        for (int i = 0; i < Math.min(k, ranking.size()); i++) {
            ScoredGuess sg = ranking.get(i);
            String extra = (indexInCandidates(sg.word) >= 0 ? " (candidate)" : "");
            if (sg.isEntropy) {
                System.out.printf("  %2d. %-10s entropy=%.4f%s%n", i+1, sg.word, sg.primaryScore, extra);
            } else {
                System.out.printf("  %2d. %-10s worst-bucket=%d%s%n", i+1, sg.word, (int)sg.primaryScore, extra);
            }
        }
    }

    private int minimaxWorstBucket(int gi, int[] candIdx) {
        int[] counts = new int[MAX_PATTERNS];
        for (int ai : candIdx) {
            int code = getFeedbackCode(gi, ai);
            counts[code]++;
        }
        int worst = 0;
        for (int c : counts) if (c > worst) worst = c;
        return worst;
    }

    private double entropyScore(int gi, int[] candIdx) {
        int[] counts = new int[MAX_PATTERNS];
        for (int ai : candIdx) {
            int code = getFeedbackCode(gi, ai);
            counts[code]++;
        }
        double ent = 0.0;
        double total = candIdx.length;
        for (int n : counts) {
            if (n == 0) continue;
            double p = n / total;
            ent -= p * (Math.log(p) / Math.log(2.0));
        }
        return ent;
    }

    // Compute or fetch feedback code for (guessIndex, actualIndex)
    private int getFeedbackCode(int gi, int ai) {
        int idx = gi * N + ai;
        int v = feedbackCache[idx] & 0xFF; // interpret as unsigned
        if (v == 0) {
            int code = computeFeedbackCode(allWords.get(gi), allWords.get(ai));
            feedbackCache[idx] = (byte) (code + 1);
            return code;
        } else {
            return v - 1;
        }
    }

    // Encode "B/Y/G" feedback as base-3 code in [0..242]
    private static int computeFeedbackCode(String guess, String actual) {
        // Two-pass Wordle rules with duplicate handling
        char[] g = guess.toCharArray();
        char[] a = actual.toCharArray();
        int[] remain = new int[26];

        // Pass 1: mark greens, count remaining letters in actual
        int[] marks = new int[WORDLEN]; // 2=G, 1=Y, 0=B
        for (int i = 0; i < WORDLEN; i++) {
            if (g[i] == a[i]) {
                marks[i] = 2; // green
            } else {
                remain[a[i] - 'a']++;
            }
        }
        // Pass 2: mark yellows if letter remains
        for (int i = 0; i < WORDLEN; i++) {
            if (marks[i] != 0) continue;
            int idx = g[i] - 'a';
            if (idx >= 0 && idx < 26 && remain[idx] > 0) {
                marks[i] = 1;
                remain[idx]--;
            }
        }
        // Encode base-3
        int code = 0;
        for (int i = 0; i < WORDLEN; i++) {
            code = code * 3 + marks[i];
        }
        return code;
    }

    // Parse user-provided feedback like "GYBBG" or "20100" into code
    private static int parseFeedback(String s) {
        if (s.length() != WORDLEN) return -1;
        int code = 0;
        for (int i = 0; i < WORDLEN; i++) {
            char c = s.charAt(i);
            int v;
            if (c == 'G' || c == 'g' || c == '2') v = 2;
            else if (c == 'Y' || c == 'y' || c == '1') v = 1;
            else if (c == 'B' || c == 'b' || c == '0') v = 0;
            else return -1;
            code = code * 3 + v;
        }
        return code;
    }

    // Helper for scoring guesses
    private static class ScoredGuess {
        final String word;
        final double primaryScore; // worst-bucket (lower is better) or entropy (higher is better)
        final int tieBias; // 0 if in candidates, 1 otherwise
        final boolean isEntropy;

        ScoredGuess(String w, int worstBucket, int tieBias, boolean isEntropy) {
            this.word = w;
            this.primaryScore = worstBucket;
            this.tieBias = tieBias;
            this.isEntropy = isEntropy;
        }
        ScoredGuess(String w, double entropy, int tieBias, boolean isEntropy) {
            this.word = w;
            this.primaryScore = entropy;
            this.tieBias = tieBias;
            this.isEntropy = isEntropy;
        }
    }

    private static void sortMinimax(List<ScoredGuess> list) {
        Collections.sort(list, new Comparator<ScoredGuess>() {
            @Override public int compare(ScoredGuess a, ScoredGuess b) {
                int c = Double.compare(a.primaryScore, b.primaryScore); // lower is better
                if (c != 0) return c;
                c = Integer.compare(a.tieBias, b.tieBias); // prefer in-candidate (0)
                if (c != 0) return c;
                return a.word.compareTo(b.word);
            }
        });
    }

    private static void sortEntropy(List<ScoredGuess> list) {
        Collections.sort(list, new Comparator<ScoredGuess>() {
            @Override public int compare(ScoredGuess a, ScoredGuess b) {
                int c = -Double.compare(a.primaryScore, b.primaryScore); // higher is better
                if (c != 0) return c;
                c = Integer.compare(a.tieBias, b.tieBias);
                if (c != 0) return c;
                return a.word.compareTo(b.word);
            }
        });
    }
}
