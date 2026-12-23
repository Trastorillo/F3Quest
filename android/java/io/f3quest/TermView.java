package io.f3quest;

import android.app.Activity;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ScrollView;

/** Una ventana TermScreen con botones de Android de verdad (foco, puntero y lector de pantalla son los suyos). */
final class TermView extends ViewGroup {
    final TermScreen screen = new TermScreen();
    private final float unit;  // píxeles por medida; el tamaño de letra del sistema lo agranda todo
    private final CanvasPen pen = new CanvasPen();

    private static final class CanvasPen implements TermScreen.Pen {
        final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        final Paint solid = new Paint();
        final Typeface plain = Typeface.MONOSPACE, strong = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD);
        Canvas canvas;

        @Override
        public float textWidth(String s, float size, boolean bold) {
            paint.setTypeface(bold ? strong : plain);
            paint.setTextSize(size);
            return paint.measureText(s);
        }

        @Override
        public void text(String s, float x, float y, float size, boolean bold, int argb) {
            paint.setTypeface(bold ? strong : plain);
            paint.setTextSize(size);
            paint.setColor(argb);
            canvas.drawText(s, x, y, paint);
        }

        @Override
        public void fill(float x, float y, float w, float h, int argb) {
            solid.setColor(argb);
            canvas.drawRect(x, y, x + w, y + h, solid);
        }
    }

    /** Botón pintado por TermScreen. */
    final class Key extends Button {
        final TermScreen.Item item = new TermScreen.Item();

        Key(Context c) {
            super(c);
            setBackground(null);
            setAllCaps(false);
            setStateListAnimator(null);
            setDefaultFocusHighlightEnabled(false);
        }

        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }

        @Override
        public void onHoverChanged(boolean hovered) {
            super.onHoverChanged(hovered);
            invalidate();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            canvas.save();
            canvas.scale(unit, unit);
            pen.canvas = canvas;
            TermScreen.button(pen, item, getWidth() / unit, getHeight() / unit, isEnabled(), isEnabled() && (isHovered() || isFocused()), isPressed());
            canvas.restore();
        }
    }

    TermView(Context c) {
        super(c);
        unit = c.getResources().getDisplayMetrics().density * Math.max(1, c.getResources().getConfiguration().fontScale);
        setWillNotDraw(false);
        try {
            screen.version = "Version " + c.getPackageManager().getPackageInfo(c.getPackageName(), 0).versionName;
        } catch (PackageManager.NameNotFoundException e) {
            throw new IllegalStateException(e);
        }
    }

    /** La ventana entera, con desplazamiento si no cabe. */
    void show(Activity a) {
        if (a.getActionBar() != null) a.getActionBar().hide();  // repetía el nombre y quitaba sitio
        ScrollView s = new ScrollView(a);
        s.setBackgroundColor(TermScreen.BACK);
        s.setFillViewport(true);
        s.addView(this);
        a.setContentView(s);
    }

    Key button(String text, OnClickListener l) {
        Key k = new Key(getContext());
        k.setText(text);
        k.setOnClickListener(l);
        add(k, k.item);
        return k;
    }

    /** Otra vista (el cuadro donde se escribe la celda), con ese alto. */
    void field(View v, float height) {
        TermScreen.Item it = new TermScreen.Item();
        it.height = height;
        add(v, it);
    }

    private void add(View v, TermScreen.Item it) {
        v.setTag(it);
        screen.items.add(it);
        addView(v);
    }

    /** Tras cambiar screen. */
    void changed() {
        setContentDescription(screen.spoken());
        requestLayout();
        invalidate();
    }

    @Override
    protected void onMeasure(int ws, int hs) {
        final int w = MeasureSpec.getSize(ws);
        for (int i = 0; i < getChildCount(); ++i) {
            View v = getChildAt(i);
            TermScreen.Item it = (TermScreen.Item) v.getTag();
            it.visible = v.getVisibility() != GONE;
            if (v instanceof Key) it.text = ((Key) v).getText().toString();
        }
        final float h = screen.layout(pen, w / unit, MeasureSpec.getMode(hs) == MeasureSpec.UNSPECIFIED ? 0 : MeasureSpec.getSize(hs) / unit);
        for (int i = 0; i < getChildCount(); ++i) {
            View v = getChildAt(i);
            TermScreen.Item it = (TermScreen.Item) v.getTag();
            v.measure(MeasureSpec.makeMeasureSpec(Math.round(it.w * unit), MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(Math.round(it.h * unit), MeasureSpec.EXACTLY));
        }
        setMeasuredDimension(w, Math.round(h * unit));
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        for (int i = 0; i < getChildCount(); ++i) {
            View v = getChildAt(i);
            TermScreen.Item it = (TermScreen.Item) v.getTag();
            final int x = Math.round(it.x * unit), y = Math.round(it.y * unit);
            if (v.getVisibility() != GONE) v.layout(x, y, x + v.getMeasuredWidth(), y + v.getMeasuredHeight());
        }
    }

    @Override
    protected void onDraw(Canvas canvas) {
        canvas.save();
        canvas.scale(unit, unit);
        pen.canvas = canvas;
        screen.paint(pen);
        canvas.restore();
    }
}
