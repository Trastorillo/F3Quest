package io.f3quest;

import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.os.Handler;
import android.os.HandlerThread;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.HashSet;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Las emisoras de internet de la radio del Vertibird, del mismo directorio que la página Radio Mundial de Trastorillo
 * (radio-browser.info). C++ pide una lista o una emisora por su número y pregunta cómo va; aquí no se espera a nadie. Solo se
 * ponen direcciones que da el directorio, y solo por https.
 */
public final class WorldRadio {
    public static final int OFF = 0, TUNING = 1, ON = 2, FAILED = 3;
    private static final String[] MIRRORS = {"https://de1.api.radio-browser.info", "https://de2.api.radio-browser.info",
        "https://fi1.api.radio-browser.info", "https://nl1.api.radio-browser.info"};
    private static final int TIMEOUT = 6000, PATIENCE = 20000, AGAIN = 3000, TRIES = 3;  // ms
    private static final int BIGGEST = 4 << 20;  // bytes de una lista

    private final ExecutorService asking = Executors.newSingleThreadExecutor();
    private final Handler hand;  // todo lo de la emisora, en este hilo
    private final HandlerThread thread;
    private MediaPlayer player;
    private volatile int token, tries;  // token: lo que llega de una emisora anterior no cuenta
    private String wanted = "";
    private boolean hushed;

    private String reply;
    private int asked;
    private volatile int state = OFF;
    private volatile String name = "";
    private volatile float left = 0, right = 0;

    public WorldRadio() {
        thread = new HandlerThread("radio");
        thread.start();
        hand = new Handler(thread.getLooper());
    }

    // ---- las listas

    /** code: "?" los países; "" las más oídas; si no, las de ese país. La respuesta, en list(). */
    public void look(String code) {
        final int mine;
        synchronized (this) {
            mine = ++asked;
            reply = null;
        }
        asking.execute(() -> {
            String r;
            try {
                r = code + "\n" + (code.equals("?") ? countries() : stations(code));
            } catch (Exception e) {
                android.util.Log.w("F3Quest", "radio: lista: " + e);
                r = code + "\n!";
            }
            synchronized (this) {
                if (mine == asked) reply = r;
            }
        });
    }

    /** Lo pedido con look, una vez: el código y, en cada renglón, número, nombre y algo más, separados por tabuladores. "" aún no. */
    public synchronized String list() {
        String r = reply == null ? "" : reply;
        reply = null;
        return r;
    }

    private static String countries() throws Exception {
        JSONArray a = new JSONArray(get("/json/countries?hidebroken=true&order=stationcount&reverse=true"));
        StringBuilder s = new StringBuilder();
        HashSet<String> seen = new HashSet<>();
        for (int i = 0; i < a.length(); ++i) {
            JSONObject o = a.getJSONObject(i);
            String code = o.optString("iso_3166_1").toUpperCase(Locale.ROOT);
            if (!code.matches("[A-Z]{2}") || !seen.add(code)) continue;
            s.append(code).append('\t').append(clean(new Locale("", code).getDisplayCountry(Locale.ENGLISH), code)).append('\t').append(o.optInt("stationcount")).append('\n');
        }
        return s.toString();
    }

    private static String stations(String code) throws Exception {
        if (!code.isEmpty() && !code.matches("[A-Z]{2}")) throw new IOException("país");
        JSONArray a = new JSONArray(get("/json/stations/search?" + (code.isEmpty() ? "" : "countrycode=" + code + "&")
            + "is_https=true&hidebroken=true&order=clickcount&reverse=true&limit=200"));
        StringBuilder s = new StringBuilder();
        HashSet<String> seen = new HashSet<>();
        for (int i = 0; i < a.length(); ++i) {
            JSONObject o = a.getJSONObject(i);
            String id = o.optString("stationuuid"), what = title(o);
            if (!id.matches("[0-9a-fA-F-]{36}") || !seen.add(what)) continue;
            String more = code.isEmpty() ? o.optString("countrycode") : o.optInt("bitrate") > 0 ? o.optInt("bitrate") + "K" : "";
            s.append(id).append('\t').append(what).append('\t').append(clean(more, "")).append('\n');
        }
        return s.toString();
    }

    private static String title(JSONObject o) {
        String site = o.optString("homepage").replaceFirst("^https?://(www\\.)?", "").replaceFirst("[/?#].*$", "");
        return clean(o.optString("name"), clean(site, "RADIO"));
    }

    // Lo que sabe escribir la pantalla: letras latinas y cirílicas. Un nombre en otra escritura se cambia por instead
    private static String clean(String s, String instead) {
        StringBuilder b = new StringBuilder();
        int letters = 0;
        for (char c : java.text.Normalizer.normalize(s, java.text.Normalizer.Form.NFC).toCharArray()) {
            boolean known = c >= ' ' && c < 0x7F || c >= 0xC0 && c <= 0xFF || c >= 0x400 && c <= 0x4FF;
            if (known && Character.isLetterOrDigit(c)) ++letters;
            b.append(known ? c : ' ');
        }
        String r = b.toString().replaceAll("\\s+", " ").trim();
        return letters < 2 ? instead : r.length() > 60 ? r.substring(0, 60) : r;
    }

    private static String get(String path) throws IOException {
        IOException last = null;
        for (String m : MIRRORS) {
            HttpURLConnection c = null;
            try {
                c = (HttpURLConnection) new URL(m + path).openConnection();
                c.setConnectTimeout(TIMEOUT);
                c.setReadTimeout(TIMEOUT);
                c.setRequestProperty("User-Agent", "F3Quest");
                c.setRequestProperty("Accept", "application/json");
                if (c.getResponseCode() != 200) throw new IOException("HTTP " + c.getResponseCode());
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] part = new byte[16384];
                try (InputStream in = c.getInputStream()) {
                    for (int n; (n = in.read(part)) > 0; ) {
                        out.write(part, 0, n);
                        if (out.size() > BIGGEST) throw new IOException("demasiado grande");
                    }
                }
                return out.toString("UTF-8");
            } catch (IOException e) {
                last = e;
            } finally {
                if (c != null) c.disconnect();
            }
        }
        throw last;
    }

    // ---- la emisora

    public void play(String id) {
        if (!id.matches("[0-9a-fA-F-]{36}")) return;
        state = TUNING;
        name = "";
        hand.post(() -> {
            wanted = id;
            tries = 0;
            state = TUNING;  // otra vez: la de antes ha podido decir algo entretanto
            name = "";
            start();
        });
    }

    public void stop() {
        state = OFF;
        name = "";
        hand.post(() -> {
            wanted = "";
            drop();
            state = OFF;
            name = "";
        });
    }

    public int state() { return state; }

    public String name() { return name; }

    /** De 0 a 1 en cada oído. */
    public void volume(float l, float r) {
        if (Math.abs(l - left) < 0.004f && Math.abs(r - right) < 0.004f) return;
        left = l;
        right = r;
        hand.post(() -> {
            if (player != null) player.setVolume(left, right);
        });
    }

    /** La app pasa a segundo plano o vuelve: la emisora es en directo, así que se deja y se vuelve a poner. */
    public void hush(boolean quiet) {
        hand.post(() -> {
            if (hushed == quiet) return;
            hushed = quiet;
            if (quiet) drop();
            else if (!wanted.isEmpty()) {
                tries = 0;
                state = TUNING;
                start();
            }
        });
    }

    public void close() {
        state = OFF;
        asking.shutdownNow();
        hand.post(this::drop);
        thread.quitSafely();
    }

    private void drop() {
        ++token;
        if (player != null) player.release();
        player = null;
    }

    private void start() {
        drop();
        if (wanted.isEmpty() || hushed) return;
        final int mine = token;
        final String id = wanted;
        new Thread(() -> {  // preguntar la dirección, sin parar a nadie
            String url = "", what = "";
            try {
                JSONArray a = new JSONArray(get("/json/stations/byuuid/" + id));
                if (a.length() > 0) {
                    JSONObject o = a.getJSONObject(0);
                    url = o.optString("url_resolved");
                    if (!url.startsWith("https://")) url = o.optString("url");
                    what = title(o);
                }
            } catch (Exception e) {
                android.util.Log.w("F3Quest", "radio: emisora: " + e);
            }
            final String at = url, called = what;
            hand.post(() -> {
                if (mine == token) open(at, called, mine);
            });
            if (tries == 0 && !at.isEmpty()) {
                try {
                    get("/json/url/" + id);  // el directorio pide que se le cuente cada vez que se pone una: así ordena las más oídas
                } catch (IOException e) {
                    // sin ello también suena
                }
            }
        }, "radio-direccion").start();
    }

    private void open(String url, String called, int mine) {
        name = called;
        if (!url.startsWith("https://")) {
            fail(mine);
            return;
        }
        try {
            player = new MediaPlayer();  // sus avisos llegan a este hilo, que tiene Looper
            player.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build());
            player.setVolume(left, right);
            player.setOnPreparedListener(p -> {
                if (mine != token) return;
                p.start();
                tries = 0;
                state = ON;
            });
            player.setOnErrorListener((p, what, extra) -> {
                android.util.Log.w("F3Quest", "radio: no suena: " + what + " " + extra);
                fail(mine);
                return true;
            });
            player.setOnCompletionListener(p -> fail(mine));  // una emisora no se acaba: se ha cortado
            player.setDataSource(url);
            player.prepareAsync();
        } catch (Exception e) {
            android.util.Log.w("F3Quest", "radio: no se abre: " + e);
            fail(mine);
            return;
        }
        hand.postDelayed(() -> {
            if (mine == token && state == TUNING) fail(mine);
        }, PATIENCE);
    }

    private void fail(int mine) {
        if (mine != token) return;
        drop();
        if (++tries >= TRIES) {
            state = FAILED;
            return;
        }
        state = TUNING;
        final int next = token;
        hand.postDelayed(() -> {
            if (next == token) start();
        }, AGAIN);
    }
}
