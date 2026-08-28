// WordleSolver.java
// Java 8 Wordle solver — EXACT minimax per user's definition, with early-out.
// Definition implemented:
//   For each guess X, for each target Y in candidates:
//     let f = feedback(X, Y);
//     N(X, Y) = |{ Z in candidates : feedback(X, Z) == f }|
//   worst(X) = max over Y of N(X, Y)
//   Choose X minimizing worst(X).
//
// Defaults to /usr/share/dict/words; guesses == candidates by default.
// --cstyle prints terse lines for fair perf comparison with C.
import java.io.*;
import java.util.*;

public class WordleSolver {
    private static final int WORDLEN = 5;
    private static final int MAX_PATTERNS = 243;
    private static final String DEFAULT_DICT = "/usr/share/dict/words";

    private List<String> allWords = new ArrayList<>();
    private List<String> candidates = new ArrayList<>();
    private Map<String,Integer> indexByWord = new HashMap<>();
    private int N;
    private byte[] feedbackCache; // flattened N*N; store code+1 (0 = unset)

    private boolean hardMode = false;
    private int topN = 5;
    private String firstGuess = null;
    private boolean interactive = false;
    private boolean cstyle = false;

    private static final String HELP =
        "Usage: java WordleSolver [<words.txt>] [--answers answers.txt] [--hard] [--first GUESS] [--top N] [--interactive] [--cstyle]\\n" +
        "Defaults: words.txt=" + DEFAULT_DICT + ", guesses=candidates.\\n";

    public static void main(String[] args) throws Exception { new WordleSolver().run(args); }

    private void run(String[] args) throws Exception {
        String wordsFile = null, answersFile = null;
        for (int i = 0; i < args.length; i++) {
            String a = args[i];
            if (a.startsWith("--")) {
                switch (a) {
                    case "--answers":
                        if (i+1 >= args.length) die("Missing file after --answers");
                        answersFile = args[++i];
                        break;
                    case "--hard":
                        hardMode = true;
                        break;
                    case "--first":
                        if (i+1 >= args.length) die("Missing GUESS after --first");
                        firstGuess = args[++i].toLowerCase(Locale.ROOT);
                        break;
                    case "--top":
                        if (i+1 >= args.length) die("Missing N after --top");
                        topN = Math.max(1, Integer.parseInt(args[++i]));
                        break;
                    case "--interactive":
                        interactive = true;
                        break;
                    case "--cstyle":
                        cstyle = true;
                        break;
                    case "--help": case "-h":
                        System.out.print(HELP);
                        return;
                    default:
                        die("Unknown option: " + a);
                }
            } else if (wordsFile == null) {
                wordsFile = a;
            } else {
                die("Unexpected argument: " + a);
            }
        }
        if (wordsFile == null) wordsFile = DEFAULT_DICT;

        // Load guesses
        allWords = loadWords(wordsFile);
        if (allWords.isEmpty()) die("No words loaded from " + wordsFile);
        for (int i = 0; i < allWords.size(); i++) indexByWord.put(allWords.get(i), i);

        // Candidates
        if (answersFile != null) {
            candidates = loadWords(answersFile);
            if (candidates.isEmpty()) die("No words loaded from " + answersFile);
            for (String w : candidates) if (!indexByWord.containsKey(w)) die("answers word not in guess list: " + w);
        } else {
            candidates = new ArrayList<>(allWords);
        }

        N = allWords.size();
        long sz = (long) N * (long) N;
        if (sz > Integer.MAX_VALUE) die("Too many words for cache: " + N);
        feedbackCache = new byte[(int) sz];

        if (firstGuess != null && !indexByWord.containsKey(firstGuess)) die("First guess not in list: " + firstGuess);

        if (interactive) {
            interactiveLoop();
        } else {
            List<Scored> ranking = rankMinimaxExact(currentGuessPool());
            if (cstyle) {
                int limit = Math.min(topN, ranking.size());
                for (int i = 0; i < limit; i++) {
                    Scored s = ranking.get(i);
                    System.out.println(s.word + " " + s.worst);
                }
            } else {
                printTop(ranking, topN);
            }
        }
    }

    private static void die(String msg) { System.err.println(msg); System.exit(1); }

    private static List<String> loadWords(String file) throws IOException {
        List<String> out = new ArrayList<>();
        try (BufferedReader br = new BufferedReader(new FileReader(file))) {
            String line;
            while ((line = br.readLine()) != null) {
                String w = line.trim();
                if (w.length() != WORDLEN) continue;
                // Lowercase; accept only a-z letters
                w = w.toLowerCase(Locale.ROOT);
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

    private List<String> currentGuessPool() { return hardMode ? candidates : allWords; }

    // EXACT minimax per user's definition, implemented via bucket counts, with early-out.
    private List<Scored> rankMinimaxExact(List<String> guessPool) {
        int C = candidates.size();
        if (C == 0) return Collections.emptyList();
        int[] candIdx = new int[C];
        for (int i = 0; i < C; i++) candIdx[i] = indexByWord.get(candidates.get(i));

        List<Scored> out = new ArrayList<>(guessPool.size());
        int bestCutoff = Integer.MAX_VALUE;

        // Preserve load order for determinism
        for (String X : guessPool) {
            Integer giObj = indexByWord.get(X);
            if (giObj == null) continue;
            int gi = giObj;

            // N(X,Y) is computed implicitly by group sizes (bucket counts) for feedback codes
            int worst = worstCaseForGuessIndex(gi, candIdx, bestCutoff);

            out.add(new Scored(X, worst));

            if (worst < bestCutoff) bestCutoff = worst;
        }

        // Sort: by worst asc, then lexicographic
        out.sort((a,b) -> {
            int c = Integer.compare(a.worst, b.worst);
            if (c != 0) return c;
            return a.word.compareTo(b.word);
        });
        return out;
    }

    // For a fixed guess index gi:
    //   For each target Y in candidates:
    //     f = feedback(gi, Y);
    //     counts[f]++
    //   worst = max_f counts[f]
    // Early-out: if current worst >= bestCutoff, return immediately.
    private int worstCaseForGuessIndex(int gi, int[] candIdx, int bestCutoff) {
        int[] counts = new int[MAX_PATTERNS]; // sizes of buckets for each feedback code
        int worst = 0;
        for (int ai : candIdx) {
            int f = getFeedbackCode(gi, ai);
            int m = ++counts[f];          // N(X,Y) increments the bucket for f
            if (m > worst) {
                worst = m;                // worst = max over Y of N(X,Y)
                if (worst >= bestCutoff)  // early-out: cannot beat best so far
                    return worst;
            }
        }
        return worst;
    }

    private int getFeedbackCode(int gi, int ai) {
        int idx = gi * N + ai;
        int v = feedbackCache[idx] & 0xFF;
        if (v == 0) {
            int code = computeFeedbackCode(allWords.get(gi), allWords.get(ai));
            feedbackCache[idx] = (byte) (code + 1);
            return code;
        } else {
            return v - 1;
        }
    }

    // Wordle feedback with duplicate handling, encoded base-3 (0=B,1=Y,2=G).
    private static int computeFeedbackCode(String guess, String actual) {
        char[] g = guess.toCharArray();
        char[] a = actual.toCharArray();
        int[] remain = new int[26];
        int[] marks = new int[WORDLEN]; // 0=B,1=Y,2=G

        // Pass 1: greens and count remaining letters
        for (int i = 0; i < WORDLEN; i++) {
            if (g[i] == a[i]) {
                marks[i] = 2;
            } else {
                remain[a[i]-'a']++;
            }
        }
        // Pass 2: yellows where letters remain
        for (int i = 0; i < WORDLEN; i++) {
            if (marks[i] != 0) continue;
            int idx = g[i]-'a';
            if (idx >= 0 && idx < 26 && remain[idx] > 0) {
                marks[i] = 1;
                remain[idx]--;
            }
        }
        // Pack base-3
        int code = 0;
        for (int i = 0; i < WORDLEN; i++) code = code * 3 + marks[i];
        return code;
    }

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

    private void interactiveLoop() throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in));
        String forced = firstGuess;
        while (true) {
            if (candidates.isEmpty()) { if (!cstyle) System.out.println("No candidates remain."); return; }
            if (candidates.size() == 1) {
                if (cstyle) System.out.println(candidates.get(0));
                else System.out.println("Answer: " + candidates.get(0));
                return;
            }
            String guess;
            if (forced != null) { guess = forced; forced = null; }
            else {
                List<Scored> ranking = rankMinimaxExact(currentGuessPool());
                guess = ranking.get(0).word;
                if (!cstyle) printTop(ranking, topN);
            }
            if (cstyle) System.out.println("guess: " + guess);
            else { System.out.println("Guess: " + guess); System.out.print("Enter feedback (GYBBG / 20100): "); }
            String fbLine = in.readLine();
            if (fbLine == null) return;
            int code = parseFeedback(fbLine.trim());
            if (code < 0) { if (!cstyle) System.out.println("Invalid feedback."); continue; }
            int gi = indexByWord.get(guess);
            List<String> next = new ArrayList<>();
            for (String cand : candidates) {
                int ai = indexByWord.get(cand);
                if (getFeedbackCode(gi, ai) == code) next.add(cand);
            }
            candidates = next;
            if (cstyle) System.out.println("remaining: " + candidates.size());
            else System.out.println("Remaining: " + candidates.size());
        }
    }

    private void printTop(List<Scored> ranking, int k) {
        System.out.println("Minimax suggestions (worst-bucket, exact):");
        int limit = Math.min(k, ranking.size());
        for (int i = 0; i < limit; i++) {
            Scored s = ranking.get(i);
            System.out.printf("  %2d. %-10s %d%n", i+1, s.word, s.worst);
        }
    }

    private static class Scored {
        final String word; final int worst;
        Scored(String w, int wb) { word = w; worst = wb; }
    }
}
