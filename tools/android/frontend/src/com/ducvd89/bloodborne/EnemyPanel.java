package com.ducvd89.bloodborne;

/** Where the enemy panel goes: under the mini map, or beside it when there is more room; and how its triangles are filled. No Android
 *  classes: EnemyView paints it with a Canvas, tests/android/EnemyPanelTest with Java2D. */
final class EnemyPanel {
    /** The panel's width in heights of a capital letter (panel.hpp), and about what a full one needs in height. */
    private static final float WIDE=25.5f, FULL=39, LEAST=30;
    private static final float LETTER_DP=7.2f, GAP_DP=6;

    int unit, roomWidth, roomHeight; // for the game process: a capital's height, and the most the panel may take; pixels
    float left, top, scale;          // after place()

    private float screenW, screenH, miniLeft, miniTop, miniSide, gap; private boolean mini;

    /** screenW, screenH: the view; mini*: the mini map's square (side 0: not placed yet); dp: pixels per dp; size: 1 is medium. */
    void measure(float screenW,float screenH,float miniLeft,float miniTop,float miniSide,boolean miniShown,float dp,float size) {
        this.screenW=screenW; this.screenH=screenH; this.miniLeft=miniLeft; this.miniTop=miniTop; this.miniSide=miniSide; mini=miniShown && miniSide>0;
        gap=GAP_DP*dp;
        float all=screenH-2*gap, letter=Math.min(LETTER_DP*dp*size,Math.min(all/FULL,screenW*.45f/WIDE));
        float below=all;
        if (mini) {
            below=screenH-gap-under();
            if (beside(letter*WIDE)) below=Math.max(below,all);
            else if (below<all/2) below=all; // a mini map low on the screen: over a part of it rather than a stub
            letter=Math.min(letter,below/LEAST);
        }
        unit=Math.max(8,Math.round(letter));
        while (unit>8 && unit*WIDE>screenW-2*gap) --unit;
        roomWidth=Math.round(unit*WIDE)+1; roomHeight=Math.max(1,(int)below);
    }
    private float under() { return miniTop+miniSide+gap; }
    private boolean right() { return miniSide<=0 || miniLeft+miniSide/2>screenW/2; }
    private boolean beside(float width) { return (right() ? miniLeft : screenW-miniLeft-miniSide)-2*gap>=width; }

    /** Places a panel of this size: left, top and scale (1 unless it is larger than the screen). */
    void place(float width,float height) {
        scale=Math.min(1,Math.min((screenW-2*gap)/width,(screenH-2*gap)/height));
        float w=width*scale, h=height*scale;
        if (!mini) { // clear of the echoes and insight at the top right
            left=right() ? screenW-gap-w : gap; top=screenH*.155f;
        } else if (under()+h<=screenH-gap+1 || !beside(w)) {
            left=right() ? miniLeft+miniSide-w : miniLeft; top=under();
        } else {
            left=right() ? miniLeft-gap-w : miniLeft+miniSide+gap; top=miniTop;
        }
        left=Math.max(gap,Math.min(left,screenW-gap-w)); top=Math.max(gap,Math.min(top,screenH-gap-h));
    }

    interface Pen {
        void move(float x,float y);
        void line(float x,float y);
        void close();
        /** Fills what was outlined since the last fill, nonzero winding. */
        void fill(int color);
    }
    /** The triangles of one colour that follow each other are one shape: their common edges leave no seam when edges are smoothed.
     *  For that all of them turn the same way. */
    static void draw(EnemyState s,Pen pen) {
        final float[] c=s.corners;
        for (int i=0;i<s.count;++i) {
            int at=i*6;
            float ax=c[at], ay=c[at+1], bx=c[at+2], by=c[at+3], cx=c[at+4], cy=c[at+5], turn=(bx-ax)*(cy-ay)-(by-ay)*(cx-ax);
            if (turn!=0) {
                pen.move(ax,ay);
                if (turn>0) { pen.line(bx,by); pen.line(cx,cy); } else { pen.line(cx,cy); pen.line(bx,by); }
                pen.close();
            }
            if (i+1==s.count || s.colors[i+1]!=s.colors[i]) pen.fill(s.colors[i]);
        }
    }
}
