package io.f3quest;

import java.util.ArrayList;
import java.util.List;

/**
 * Aspecto de las ventanas 2D de la app: un terminal de fósforo verde, dibujado entero por código (nada sale del juego).
 * Aquí están las medidas, los colores y la colocación, sin nada de Android; lo enseña TermView. Las medidas van en dp.
 */
final class TermScreen {
    /** Con lo que se dibuja. */
    interface Pen {
        float textWidth(String s, float size, boolean bold);
        /** y: la línea base. */
        void text(String s, float x, float y, float size, boolean bold, int argb);
        void fill(float x, float y, float w, float h, int argb);
    }

    // Ni negro ni blanco puros, que en las gafas cansan. El ámbar solo avisa de algo que falta
    static final int BACK = 0xFF171C16, PANEL = 0xFF1D241B, INK = 0xFFC7F5B0, DIM = 0xFF94B883, LINE = 0xFF587A4C,
        FAINT = 0xFF2B3727, WARN = 0xFFFFBE5C, DARK = 0xFF141A12;
    static final float BODY = 18, SMALL = 16, HEAD = 26, TITLE = 36, BUTTON = 20;
    private static final float MARGIN = 32, GAP = 16, PAD = 22, TWO_COLUMNS = 760;

    /** Un renglón del recuadro: mark es lo que lleva delante ("OK", "--") o null. */
    static final class Line {
        final String mark, text;
        final int color;
        Line(String mark, String text, int color) {
            this.mark = mark;
            this.text = text;
            this.color = color;
        }
    }

    /** Un hueco a la derecha: un botón, o una vista de Android (height > 0). */
    static final class Item {
        String text = "";
        boolean primary, quiet, visible = true;
        float height;
        float x, y, w, h;
    }

    String title = "", subtitle = "", version = "", panel = "", headline = "";
    boolean warn;
    /** -1: sin barra; -2: en marcha sin saber cuánto; 0 a 100. */
    int progress = -1;
    final List<Line> lines = new ArrayList<>();
    final List<Item> items = new ArrayList<>();

    private float width, height, panelX, panelY, panelW, panelH;

    static List<String> wrap(Pen p, String s, float size, boolean bold, float width) {
        List<String> out = new ArrayList<>();
        for (String par : s.split("\n", -1)) {
            String line = "";
            for (String word : par.split(" ")) {
                String next = line.isEmpty() ? word : line + " " + word;
                if (p.textWidth(next, size, bold) <= width) {
                    line = next;
                    continue;
                }
                if (!line.isEmpty()) out.add(line);
                // Una ruta larga no tiene espacios: se parte donde llegue
                while (p.textWidth(word, size, bold) > width && word.length() > 1) {
                    int n = word.length() - 1;
                    while (n > 1 && p.textWidth(word.substring(0, n), size, bold) > width) --n;
                    out.add(word.substring(0, n));
                    word = word.substring(n);
                }
                line = word;
            }
            out.add(line);
        }
        return out;
    }

    private static float lead(float size) {
        return size * 1.4f;
    }

    private float headerHeight() {
        return MARGIN + TITLE + 14 + (subtitle.isEmpty() ? 0 : lead(SMALL)) + 14;
    }

    /** Alto del recuadro con todo su texto. pen dibuja si paint es true. */
    private float body(Pen p, boolean paint) {
        final float x = panelX + PAD, w = panelW - 2 * PAD;
        float y = panelY + PAD + 12;
        for (String s : wrap(p, headline, HEAD, true, w)) {
            if (paint) p.text(s, x, y + HEAD, HEAD, true, warn ? WARN : INK);
            y += lead(HEAD);
        }
        if (progress != -1) {
            y += 10;
            if (paint) bar(p, x, y, w);
            y += 26;
        }
        if (!lines.isEmpty()) y += 8;
        for (Line l : lines) {
            if (l.text.isEmpty()) {
                y += 12;
                continue;
            }
            final float indent = l.mark == null ? 0 : 44;
            if (paint && l.mark != null) p.text(l.mark, x, y + BODY, BODY, true, l.color);
            for (String s : wrap(p, l.text, BODY, false, w - indent)) {
                if (paint) p.text(s, x + indent, y + BODY, BODY, false, l.color);
                y += lead(BODY);
            }
        }
        return y + PAD - panelY;
    }

    /** Barra de bloques, como las del terminal. Sin saber cuánto, a medio tono entera. */
    private void bar(Pen p, float x, float y, float w) {
        final int n = 40;
        final float step = w / n;
        for (int i = 0; i < n; ++i)
            p.fill(x + i * step, y, step - 3, 16, progress == -2 ? LINE : i * 100 < progress * n ? INK : FAINT);
    }

    static float buttonHeight(Pen p, Item it, float w) {
        if (it.quiet) return 48;
        return Math.max(60, wrap(p, it.text, BUTTON, it.primary, w - 40).size() * lead(BUTTON) + 24);
    }

    /** Coloca todo en una ventana de ese tamaño y devuelve el alto que ocupa (más que el de la ventana: se desplaza). */
    float layout(Pen p, float w, float h) {
        width = w;
        final boolean two = w >= TWO_COLUMNS;
        final float top = headerHeight() + 12, inner = w - 2 * MARGIN;
        panelX = MARGIN;
        panelY = top;
        panelW = two ? (inner - GAP - 8) * 0.56f : inner;
        panelH = body(p, false);
        final float x = two ? panelX + panelW + GAP + 8 : MARGIN, iw = two ? inner - panelW - GAP - 8 : inner;
        float y = two ? top : top + panelH + GAP;
        for (Item it : items) {
            if (!it.visible) continue;
            it.x = x;
            it.y = y;
            it.w = iw;
            it.h = it.height > 0 ? it.height : buttonHeight(p, it, iw);
            y += it.h + GAP;
        }
        y -= GAP;
        // El recuadro llega hasta el último botón, para que las dos columnas acaben juntas
        if (two) panelH = Math.max(panelH, y - top);
        height = Math.max(h, Math.max(y, panelY + panelH) + MARGIN);
        return height;
    }

    /** Todo menos los botones. */
    void paint(Pen p) {
        p.fill(0, 0, width, height, BACK);
        for (float y = 0; y < height; y += 4) p.fill(0, y, width, 1, 0x0CC7F5B0);  // renglones del tubo
        final float base = MARGIN + TITLE * 0.8f;
        p.text(title, MARGIN, base, TITLE, true, INK);
        p.text(version, width - MARGIN - p.textWidth(version, SMALL, false), base, SMALL, false, DIM);
        final float rule = MARGIN + TITLE + 6;
        p.fill(MARGIN, rule, width - 2 * MARGIN, 2, LINE);
        p.fill(MARGIN, rule, 2, 10, LINE);
        p.fill(width - MARGIN - 2, rule, 2, 10, LINE);
        if (!subtitle.isEmpty()) p.text(subtitle, MARGIN + 14, rule + 10 + SMALL, SMALL, false, DIM);

        p.fill(panelX, panelY, panelW, panelH, PANEL);
        frame(p, panelX, panelY, panelW, panelH, LINE, 2);
        final float tw = p.textWidth(panel, SMALL, true);
        p.fill(panelX + PAD - 8, panelY - 2, tw + 16, 6, BACK);
        p.text(panel, panelX + PAD, panelY + SMALL * 0.36f, SMALL, true, DIM);
        body(p, true);
    }

    private static void frame(Pen p, float x, float y, float w, float h, int c, float t) {
        p.fill(x, y, w, t, c);
        p.fill(x, y + h - t, w, t, c);
        p.fill(x, y + t, t, h - 2 * t, c);
        p.fill(x + w - t, y + t, t, h - 2 * t, c);
    }

    /**
     * Un botón en 0,0. Lo que va tras ": " es su valor y sale a la derecha. hot: señalado o con el foco; down: pulsado.
     */
    static void button(Pen p, Item it, float w, float h, boolean enabled, boolean hot, boolean down) {
        if (it.quiet) {
            if (hot) frame(p, 0, 0, w, h, LINE, 2);
            p.text(it.text, 14, h / 2 + SMALL * 0.36f, SMALL, false, hot ? INK : DIM);
            return;
        }
        final boolean solid = enabled && (hot || down || it.primary);
        final int back = !enabled ? BACK : down ? DIM : hot ? INK : it.primary ? 0xFF8FCB78 : PANEL;
        final int ink = !enabled ? LINE : solid ? DARK : INK;
        p.fill(0, 0, w, h, back);
        frame(p, 0, 0, w, h, !enabled ? FAINT : hot ? INK : LINE, 2);
        final int cut = it.text.indexOf(": ");
        if (cut > 0) {
            final String value = it.text.substring(cut + 2);
            final float y = h / 2 + BUTTON * 0.36f, vw = p.textWidth(value, BUTTON, true), lw = p.textWidth(it.text.substring(0, cut), BUTTON, false);
            if (lw + vw + 60 <= w) {
                p.text(it.text.substring(0, cut), 20, y, BUTTON, false, solid ? DARK : enabled ? DIM : LINE);
                p.text(value, w - 20 - vw, y, BUTTON, true, ink);
                return;
            }
        }
        final List<String> all = wrap(p, it.text, BUTTON, it.primary, w - 40);
        float y = h / 2 - (all.size() - 1) * lead(BUTTON) / 2 + BUTTON * 0.36f;
        for (String s : all) {
            p.text(s, 20, y, BUTTON, it.primary, ink);
            y += lead(BUTTON);
        }
    }

    /** Lo escrito, para el lector de pantalla. */
    String spoken() {
        StringBuilder b = new StringBuilder(title + ". " + headline + ". ");
        for (Line l : lines) if (!l.text.isEmpty()) b.append("--".equals(l.mark) ? "Missing: " : "").append(l.text).append(". ");
        return b.toString();
    }
}
