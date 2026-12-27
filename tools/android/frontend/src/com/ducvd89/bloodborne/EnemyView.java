package com.ducvd89.bloodborne;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;

/** The enemy panel over the game: a view of the game's whole layout (so a new enemy never moves the layout) that shows the panel
 *  the game process drew, next to the mini map's place. It takes no touches. AtlasScreen feeds and shows it. */
final class EnemyView extends View implements EnemyPanel.Pen {
    private final Paint fill=new Paint(Paint.ANTI_ALIAS_FLAG), copy=new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Path path=new Path();
    private final EnemyPanel panel=new EnemyPanel();
    private Bitmap picture; private Canvas canvas; private boolean have; private float width, height;
    private float size=1; private boolean miniShown, moved=true; private int miniLeft, miniTop, miniSide;

    EnemyView(Context context) {
        super(context);
        setClickable(false); setFocusable(false); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setVisibility(INVISIBLE); // not GONE: the room for the panel is known before the first enemy
    }
    void placeMini(int left,int top,int side) { miniLeft=left; miniTop=top; miniSide=side; moved=true; invalidate(); }
    void setMiniShown(boolean on) { if (miniShown!=on) { miniShown=on; moved=true; invalidate(); } }
    void setSize(float size) { if (this.size!=size) { this.size=size; moved=true; invalidate(); } }
    @Override protected void onSizeChanged(int w,int h,int oldW,int oldH) { moved=true; }

    /** The room for the panel when it changed since the last call, as lines for the game process; else null. */
    String room() {
        if (!moved || getWidth()<=0 || getHeight()<=0) return null;
        moved=false; measure();
        return "width="+panel.roomWidth+"\nheight="+panel.roomHeight+"\nunit="+panel.unit+"\n";
    }
    private void measure() { panel.measure(getWidth(),getHeight(),miniLeft,miniTop,miniSide,miniShown,getResources().getDisplayMetrics().density,size); }

    /** The state after a poll; changed: the panel is a new one. Returns whether there is one to show. */
    boolean feed(EnemyState state,boolean changed) {
        if (state.count==0) { have=false; return false; }
        if (changed || !have) { paint(state); invalidate(); }
        return have;
    }
    void clear() { have=false; }

    /** Painted once per change; the mini map next to it redraws much more often. */
    private void paint(EnemyState state) {
        int w=(int)Math.ceil(state.width)+1, h=(int)Math.ceil(state.height)+1;
        if (picture==null || picture.getWidth()<w || picture.getHeight()<h) {
            try { picture=Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888); } catch (OutOfMemoryError | IllegalArgumentException e) { picture=null; have=false; return; }
            canvas=new Canvas(picture);
        } else picture.eraseColor(0);
        EnemyPanel.draw(state,this);
        width=state.width; height=state.height; have=true;
    }
    @Override protected void onDraw(Canvas target) {
        if (!have || picture==null || getWidth()<=0) return;
        measure(); panel.place(width,height);
        target.save();
        target.translate(Math.round(panel.left),Math.round(panel.top)); target.scale(panel.scale,panel.scale);
        target.drawBitmap(picture,0,0,copy);
        target.restore();
    }
    @Override public void move(float x,float y) { path.moveTo(x,y); }
    @Override public void line(float x,float y) { path.lineTo(x,y); }
    @Override public void close() { path.close(); }
    @Override public void fill(int color) { fill.setColor(color); canvas.drawPath(path,fill); path.rewind(); }
}
