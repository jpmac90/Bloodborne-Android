package com.ducvd89.bloodborne;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.View;

/** The enemy panel over the game: a view of the game's whole layout (so a new enemy never moves the layout) that draws one
 *  EnemyPanel next to the mini map's place. It takes no touches. AtlasScreen feeds and shows it. */
final class EnemyView extends View implements EnemyPanel.Pen {
    private static final long LINGER_MS=600; // a lock that moves to the next enemy does not flicker
    private final Paint paint=new Paint(Paint.ANTI_ALIAS_FLAG|Paint.SUBPIXEL_TEXT_FLAG);
    private final EnemyPanel panel=new EnemyPanel();
    private final Typeface[] faces;
    private EnemyState.Enemy enemy; private int search, confirmed; private boolean drops=true, miniShown;
    private int miniLeft, miniTop, miniSide; private long gone;

    EnemyView(Context context,Typeface title) {
        super(context);
        faces=new Typeface[]{title,Typeface.SANS_SERIF,Typeface.create(Typeface.SANS_SERIF,Typeface.BOLD)};
        setClickable(false); setFocusable(false); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        setVisibility(GONE);
    }
    void placeMini(int left,int top,int side) { miniLeft=left; miniTop=top; miniSide=side; invalidate(); }
    void setMiniShown(boolean on) { if (miniShown!=on) { miniShown=on; invalidate(); } }
    void setDrops(boolean on) { if (drops!=on) { drops=on; invalidate(); } }

    /** The state after a poll; changed: it says something new. Returns whether there is an enemy to show. */
    boolean feed(EnemyState state,boolean changed,long now) {
        if (state.enemy!=null) {
            gone=0;
            if (changed || enemy==null) { enemy=state.enemy; search=state.search; confirmed=state.confirmed; invalidate(); }
        } else if (enemy!=null) {
            if (gone==0) gone=now;
            if (now-gone>=LINGER_MS) enemy=null;
        }
        return enemy!=null;
    }
    void clear() { enemy=null; gone=0; }

    @Override protected void onDraw(Canvas canvas) {
        if (enemy==null || getWidth()<=0) return;
        float dp=getResources().getDisplayMetrics().density;
        panel.layout(enemy,search,confirmed,drops,getWidth(),getHeight(),miniLeft,miniTop,miniSide,miniShown,dp);
        target=canvas; panel.draw(this,dp); target=null;
    }
    private Canvas target;
    @Override public float width(String text,int face,float size) { paint.setTypeface(faces[face]); paint.setTextSize(size); return paint.measureText(text); }
    @Override public void text(String text,float x,float baseline,int face,float size,int color) {
        paint.setTypeface(faces[face]); paint.setTextSize(size); paint.setColor(color); target.drawText(text,x,baseline,paint);
    }
    @Override public void box(float left,float top,float right,float bottom,float radius,int color) {
        paint.setColor(color); target.drawRoundRect(left,top,right,bottom,radius,radius,paint);
    }
    @Override public void frame(float left,float top,float right,float bottom,float radius,float stroke,int color) {
        paint.setColor(color); paint.setStyle(Paint.Style.STROKE); paint.setStrokeWidth(stroke);
        target.drawRoundRect(left,top,right,bottom,radius,radius,paint); paint.setStyle(Paint.Style.FILL);
    }
}
