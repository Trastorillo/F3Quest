package io.f3quest;

/** Versiones como 0.2.0-beta.3 (con o sin v delante), ordenadas como en semver: una beta va antes que su final. */
final class Version {
    private Version() {}

    static boolean valid(String s) {
        return s != null && s.matches("v?\\d{1,6}(\\.\\d{1,6}){1,3}(-[0-9A-Za-z]+(\\.[0-9A-Za-z]+)*)?");
    }

    static String clean(String s) {
        return s.startsWith("v") ? s.substring(1) : s;
    }

    static int compare(String a, String b) {
        String[] x = clean(a).split("-", 2), y = clean(b).split("-", 2);
        int c = parts(x[0].split("\\."), y[0].split("\\."), "0");
        if (c != 0) return c;
        if (x.length != y.length) return x.length < y.length ? 1 : -1;
        return x.length == 1 ? 0 : parts(x[1].split("\\."), y[1].split("\\."), null);
    }

    /** missing: lo que vale una parte que falta; null, que la corta va antes. */
    private static int parts(String[] a, String[] b, String missing) {
        for (int i = 0; i < Math.max(a.length, b.length); ++i) {
            String x = i < a.length ? a[i] : missing, y = i < b.length ? b[i] : missing;
            if (x == null || y == null) return x == null ? -1 : 1;
            boolean nx = x.matches("\\d{1,9}"), ny = y.matches("\\d{1,9}");
            int c = nx && ny ? Integer.compare(Integer.parseInt(x), Integer.parseInt(y))
                : nx != ny ? (nx ? -1 : 1) : x.compareTo(y);
            if (c != 0) return c;
        }
        return 0;
    }
}
