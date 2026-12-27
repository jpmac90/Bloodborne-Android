package com.ducvd89.bloodborne;

import java.util.ArrayList;
import java.util.List;

/** What the enemy panel shows and where: name, health, defenses, resistances and drops, below the mini map's place, or beside
 *  it when there is more room. No Android classes: EnemyView draws it with a Canvas, tests/android/EnemyPanelTest with Java2D. */
final class EnemyPanel {
    static final int TITLE=0, BODY=1, BOLD=2; // typefaces
    interface Pen {
        float width(String text,int face,float size);
        void text(String text,float x,float baseline,int face,float size,int color);
        void box(float left,float top,float right,float bottom,float radius,int color);
        void frame(float left,float top,float right,float bottom,float radius,float stroke,int color);
    }
    private static final int GOLD=0xffc6ad76, LIGHT=0xffe8dfc9, DIM=0xffa79f8c, BACK=0xd9121318, EDGE=0x99c6ad76, HEALTH=0xffa3262a, EMPTY=0xff3a2425, TAKEN=0xff7d786c;
    private static final float PAD=8, LINE=14, SMALL=10.5f, NORMAL=11.5f;

    float left, top, width, height; // the panel's rect after layout()
    private EnemyState.Enemy enemy; private String name, footer;
    private boolean drops; private int shownDrops;

    /** screenW, screenH: the view; mini*: the mini map's square (side 0: not placed yet); dp: pixels per dp. */
    void layout(EnemyState.Enemy e,int search,int confirmed,boolean showDrops,float screenW,float screenH,float miniLeft,float miniTop,float miniSide,boolean miniShown,float dp) {
        enemy=e; drops=showDrops;
        name=EnemyNames.of(e.name,e.npc);
        footer=e.source==EnemyState.LOCK ? "" : (e.source==EnemyState.BOSS_BAR ? "Boss" : "Last enemy hit")
            +(search==EnemyState.SEARCHING ? " \u00b7 finding lock-on "+Math.min(confirmed,3)+"/3" : "");
        float gap=6*dp;
        if (miniSide<=0) { miniSide=0; miniLeft=screenW-gap; miniTop=gap; }
        width=Math.min(Math.max(miniSide,196*dp),screenW*.45f);
        float below=miniShown && miniSide>0 ? miniTop+miniSide+gap : miniTop, roomBelow=screenH-gap-below, full=need(e.drops.length)*dp;
        boolean rightHalf=miniLeft+miniSide/2>screenW/2;
        float free=(rightHalf ? miniLeft : screenW-miniLeft-miniSide)-2*gap; // next to the mini map
        boolean beside=miniShown && miniSide>0 && full>roomBelow && screenH-2*gap>roomBelow+LINE*2*dp && free>=140*dp;
        if (beside) width=Math.min(width,free);
        float room=beside ? screenH-2*gap : roomBelow;
        if (!beside && room<need(Math.min(3,e.drops.length))*dp) { below=Math.max(gap,screenH-gap-full); room=screenH-gap-below; } // a mini map near the bottom that is off
        shownDrops=e.drops.length;
        while (shownDrops>0 && need(shownDrops)*dp>room) --shownDrops;
        height=need(shownDrops)*dp;
        if (beside) {
            left=rightHalf ? miniLeft-gap-width : miniLeft+miniSide+gap;
            top=Math.max(gap,Math.min(miniTop,screenH-gap-height));
        } else { left=rightHalf ? miniLeft+miniSide-width : miniLeft; top=below; }
        left=Math.max(gap,Math.min(left,screenW-gap-width));
    }
    /** The height in dp with this many drops listed. */
    private float need(int listed) {
        float h=PAD*2+18+16; // name, health
        if (enemy.is(EnemyState.PARAMS)) h+=LINE*8+8; // two headings, defenses (4), resistances (2)
        else h+=LINE;
        if (drops && enemy.is(EnemyState.PARAMS)) h+=LINE+4+(enemy.drops.length==0 ? LINE : LINE*listed+(listed<enemy.drops.length ? LINE : 0));
        if (!footer.isEmpty()) h+=LINE;
        return h;
    }

    void draw(Pen pen,float dp) {
        if (enemy==null) return;
        EnemyState.Enemy e=enemy;
        float x=left+PAD*dp, right=left+width-PAD*dp, y=top+PAD*dp;
        pen.box(left,top,left+width,top+height,6*dp,BACK);
        pen.frame(left,top,left+width,top+height,6*dp,dp,EDGE);
        float size=16*dp;
        String line=fit(pen,name,EnemyPanel.TITLE,size,right-x);
        pen.text(line,x,y+13*dp,TITLE,size,GOLD);
        y+=18*dp;
        // health
        float part=e.maxHp>0 ? Math.max(0,Math.min(1,e.hp/(float)e.maxHp)) : 0;
        pen.box(x,y+dp,right,y+13*dp,2*dp,EMPTY);
        if (part>0) pen.box(x,y+dp,Math.max(x+2*dp,x+(right-x)*part),y+13*dp,2*dp,HEALTH);
        String percent=Math.round(part*100)==0 && e.hp>0 ? "<1%" : Math.round(part*100)+"%";
        String health=e.hp+" / "+e.maxHp;
        float bar=shrink(NORMAL*dp,pen.width(health,BOLD,NORMAL*dp)+pen.width(percent,BOLD,NORMAL*dp),right-x-14*dp);
        pen.text(health,x+4*dp,y+11*dp,BOLD,bar,LIGHT);
        pen.text(percent,right-4*dp-pen.width(percent,BOLD,bar),y+11*dp,BOLD,bar,LIGHT);
        y+=16*dp;
        if (!e.is(EnemyState.PARAMS)) {
            y+=LINE*dp; pen.text(fit(pen,"Its stats were not found",BODY,SMALL*dp,right-x),x,y-3*dp,BODY,SMALL*dp,DIM);
        } else {
            y=heading(pen,"Defense",x,y,dp);
            y=row(pen,x,right,y,dp,"Physical",""+e.physical,"Arcane",""+e.arcane);
            y=row(pen,x,right,y,dp,"Fire",""+e.fire,"Bolt",""+e.bolt);
            y=row(pen,x,right,y,dp,"Slash",signed(e.slash),"Blunt",signed(e.blunt));
            y=row(pen,x,right,y,dp,"Thrust",signed(e.thrust),"Poise",""+e.poise);
            y=heading(pen,"Resistance",x,y,dp);
            y=row(pen,x,right,y,dp,"Poison",""+e.resist[0],"Disease",""+e.resist[1]);
            y=row(pen,x,right,y,dp,"Bleed",""+e.resist[2],"Curse",""+e.resist[3]);
            if (drops) {
                y=heading(pen,"Drops",x,y,dp);
                if (e.drops.length==0) { y+=LINE*dp; pen.text(e.is(EnemyState.DROPS) ? "None" : "Not read",x,y-3*dp,BODY,SMALL*dp,DIM); }
                for (int i=0;i<shownDrops;++i) {
                    EnemyState.Drop d=e.drops[i];
                    y+=LINE*dp;
                    boolean taken=d.is(EnemyState.TAKEN);
                    String chance=taken ? "taken" : EnemyState.percent(d.chance)+(d.is(EnemyState.LUCK) ? "+" : "");
                    float w=pen.width(chance,BOLD,SMALL*dp);
                    String what=d.name+(d.count>1 ? " \u00d7"+d.count : "")+(d.is(EnemyState.ONCE) && !taken ? " (once)" : "");
                    pen.text(fit(pen,what,BODY,SMALL*dp,right-x-w-6*dp),x,y-3*dp,BODY,SMALL*dp,taken ? TAKEN : LIGHT);
                    pen.text(chance,right-w,y-3*dp,BOLD,SMALL*dp,taken ? TAKEN : GOLD);
                }
                if (shownDrops<e.drops.length) { y+=LINE*dp; pen.text("+"+(e.drops.length-shownDrops)+" more",x,y-3*dp,BODY,SMALL*dp,DIM); }
            }
        }
        if (!footer.isEmpty()) { y+=LINE*dp; pen.text(fit(pen,footer,BODY,SMALL*dp,right-x),x,y-2*dp,BODY,SMALL*dp,DIM); }
    }
    private static float heading(Pen pen,String text,float x,float y,float dp) {
        y+=(LINE+4)*dp; pen.text(text,x,y-3*dp,BOLD,SMALL*dp,GOLD); return y;
    }
    /** Two label and value pairs in equal columns. */
    private static float row(Pen pen,float x,float right,float y,float dp,String label,String value,String label2,String value2) {
        y+=LINE*dp; float middle=(x+right)/2;
        pair(pen,x,middle-8*dp,y,dp,label,value); pair(pen,middle+8*dp,right,y,dp,label2,value2);
        return y;
    }
    private static void pair(Pen pen,float from,float to,float y,float dp,String label,String value) {
        float size=SMALL*dp, w=pen.width(value,BOLD,size), l=pen.width(label,BODY,size);
        size=shrink(size,l+w,to-from-3*dp);
        w=pen.width(value,BOLD,size);
        pen.text(label,from,y-3*dp,BODY,size,DIM);
        pen.text(value,to-w,y-3*dp,BOLD,size,LIGHT);
    }
    /** The text size at which something that is wide at this size fits the room (a phone's font may be wider than the usual one). */
    private static float shrink(float size,float wide,float room) { return wide>room && room>0 ? size*room/wide*.99f : size; }
    private static String signed(int v) { return v>0 ? "+"+v : v<0 ? "\u2212"+(-v) : "0"; }
    private static String fit(Pen pen,String text,int face,float size,float room) {
        if (pen.width(text,face,size)<=room) return text;
        int n=text.length();
        while (n>1 && pen.width(text.substring(0,n).trim()+"\u2026",face,size)>room) --n;
        if (Character.isHighSurrogate(text.charAt(n-1)) && n>1) --n;
        return text.substring(0,n).trim()+"\u2026";
    }

    /** What the panel said, for the log report and tests. */
    static List<String> describe(EnemyState.Enemy e) {
        List<String> out=new ArrayList<>();
        out.add(EnemyNames.of(e.name,e.npc)+" (NpcParam "+e.npc+") "+e.hp+"/"+e.maxHp);
        for (EnemyState.Drop d:e.drops) out.add(d.name+" x"+d.count+" "+EnemyState.percent(d.chance)+" flags "+d.flags+" lot "+d.lot);
        return out;
    }
}
