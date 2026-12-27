package com.ducvd89.bloodborne;

import java.awt.BasicStroke;
import java.awt.Color;
import java.awt.Font;
import java.awt.GradientPaint;
import java.awt.Graphics2D;
import java.awt.RenderingHints;
import java.awt.geom.RoundRectangle2D;
import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.file.Files;

/** The enemy panel without Android: EnemyState reads the file tests/test_enemy.c wrote (BB_ENEMY_TEST_DUMP), the names' rule, and the
 *  panel's layout stays on the screen at many sizes. With a folder as the third argument it also draws previews (sample numbers).
 *  Usage: EnemyPanelTest <enemy.shm> <im_fell_english.ttf> [folder] */
public final class EnemyPanelTest {
    static void check(boolean ok,String what) { if (!ok) throw new AssertionError(what); }

    static final class Java2D implements EnemyPanel.Pen {
        final Graphics2D g; final Font[] faces; float wide=1; // wide: a font this much wider
        float minX=1e9f, minY=1e9f, maxX, maxY;
        Java2D(BufferedImage image,Font title) {
            g=image.createGraphics(); faces=new Font[]{title,new Font(Font.SANS_SERIF,Font.PLAIN,1),new Font(Font.SANS_SERIF,Font.BOLD,1)};
            g.setRenderingHint(RenderingHints.KEY_ANTIALIASING,RenderingHints.VALUE_ANTIALIAS_ON);
            g.setRenderingHint(RenderingHints.KEY_FRACTIONALMETRICS,RenderingHints.VALUE_FRACTIONALMETRICS_ON);
        }
        void see(float l,float t,float r,float b) { minX=Math.min(minX,l); minY=Math.min(minY,t); maxX=Math.max(maxX,r); maxY=Math.max(maxY,b); }
        @Override public float width(String s,int face,float size) { return (float)faces[face].deriveFont(size).getStringBounds(s,g.getFontRenderContext()).getWidth()*wide; }
        @Override public void text(String s,float x,float y,int face,float size,int color) {
            g.setFont(faces[face].deriveFont(size)); g.setColor(new Color(color,true)); g.drawString(s,x,y);
            see(x,y-size*.8f,x+width(s,face,size),y+size*.2f);
        }
        @Override public void box(float l,float t,float r,float b,float radius,int color) {
            g.setColor(new Color(color,true)); g.fill(new RoundRectangle2D.Float(l,t,r-l,b-t,radius*2,radius*2)); see(l,t,r,b);
        }
        @Override public void frame(float l,float t,float r,float b,float radius,float stroke,int color) {
            g.setColor(new Color(color,true)); g.setStroke(new BasicStroke(stroke)); g.draw(new RoundRectangle2D.Float(l,t,r-l,b-t,radius*2,radius*2));
        }
    }
    static EnemyState.Drop drop(String name,int chance,int count,int flags) { EnemyState.Drop d=new EnemyState.Drop(); d.name=name; d.chance=chance; d.count=count; d.flags=flags; return d; }
    static EnemyState.Enemy sample(int source,int npc,int hp,int max,EnemyState.Drop... drops) {
        EnemyState.Enemy e=new EnemyState.Enemy();
        e.source=source; e.npc=npc; e.hp=hp; e.maxHp=max; e.flags=EnemyState.PARAMS|EnemyState.DROPS; e.drops=drops;
        e.physical=120; e.slash=-20; e.blunt=15; e.arcane=90; e.fire=60; e.bolt=100; e.poise=30; for (int i=0;i<4;++i) e.resist[i]=150+i*20;
        return e;
    }
    static void preview(File out,Font title,EnemyState.Enemy e,int search,int confirmed,boolean mini) throws Exception {
        int w=1920, h=1080; float dp=2.5f, side=.32f*h, left=w-side-16;
        BufferedImage image=new BufferedImage(w,h,BufferedImage.TYPE_INT_RGB);
        Java2D pen=new Java2D(image,title); Graphics2D g=pen.g;
        g.setPaint(new GradientPaint(0,0,new Color(0x3b4048),0,h,new Color(0x1b1c1f))); g.fillRect(0,0,w,h);
        if (mini) { g.setColor(new Color(0x80b9a98a,true)); g.fillRect((int)left,16,(int)side,(int)side); g.setColor(new Color(0x2b2620)); g.setFont(new Font(Font.SANS_SERIF,Font.PLAIN,26)); g.drawString("mini map",left+110,190); }
        EnemyPanel p=new EnemyPanel(); p.layout(e,search,confirmed,true,w,h,left,16,side,mini,dp); p.draw(pen,dp);
        javax.imageio.ImageIO.write(image,"png",out);
    }

    public static void main(String[] args) throws Exception {
        EnemyState s=new EnemyState(new File(args[0]));
        check(s.poll() && s.mapped && s.search==EnemyState.KNOWN && s.confirmed==3 && s.enemy!=null,"the native file");
        EnemyState.Enemy e=s.enemy;
        check(e.source==EnemyState.LOCK && e.npc==102000 && e.hp==1000 && e.maxHp==1000 && e.physical==100 && e.slash==-20 && e.blunt==10 && e.arcane==80 && e.fire==60 && e.bolt==90,"stats");
        check(e.resist[0]==150 && e.resist[3]==153 && e.poise==30 && e.echoes==70 && e.drops.length==4 && EnemyNames.of(e.name,e.npc).equals("Huntsman"),"resistances, name");
        check(e.drops[0].name.equals("Blood Vial") && e.drops[0].count==2 && EnemyState.percent(e.drops[0].chance).equals("10%") && e.drops[0].is(EnemyState.LUCK),"drop 1");
        check(e.drops[2].name.equals("Kos\u2014\u8840 \uD83D\uDC80") && e.drops[2].is(EnemyState.TAKEN) && e.drops[3].name.equals("Blood gem or rune #77"),"drops 3, 4");
        check(!s.poll(),"unchanged file"); s.close();
        File missing=new File(args[0]+".none"); check(!new EnemyState(missing).poll(),"missing file");
        File junk=File.createTempFile("enemy",".shm"); Files.write(junk.toPath(),new byte[4096]); check(!new EnemyState(junk).poll(),"no magic"); junk.delete();

        check(EnemyNames.of("",803000).equals("Plain Doll") && EnemyNames.of("",10200080).equals("Executioner") && EnemyNames.of("",110304040).equals("Merciless Watcher")
            && EnemyNames.of("",325303142).equals("Mad One") && EnemyNames.of("",333301550).equals("Pthumerian Undead") && EnemyNames.of("Cleric Beast",1).equals("Cleric Beast")
            && EnemyNames.of("",6590).equals("Hunter or townsperson") && EnemyNames.of("",660000).equals("Enemy c6600"),"names");
        check(EnemyState.percent(5000).equals("0.5%") && EnemyState.percent(120000).equals("12%") && EnemyState.percent(1000000).equals("100%")
            && EnemyState.percent(20000).equals("2%") && EnemyState.percent(100).equals("<0.1%") && EnemyState.percent(99900).equals("10%"),"percent");

        Font title=Font.createFont(Font.TRUETYPE_FONT,new File(args[1]));
        int cases=0;
        EnemyState.Drop[] many=new EnemyState.Drop[36]; for (int i=0;i<36;++i) many[i]=drop("A drop with a rather long name, number "+i,i*1000+1,i%3,i%8);
        EnemyState.Enemy full=sample(EnemyState.HIT,452000,99999999,99999999,many); full.physical=full.arcane=full.fire=full.bolt=65535; full.slash=-32768;
        EnemyState.Enemy unknown=sample(EnemyState.LOCK,-1,0,1); unknown.flags=0;
        BufferedImage scratch=new BufferedImage(8,8,BufferedImage.TYPE_INT_RGB);
        for (int[] size:new int[][]{{1920,1080},{1280,720},{1240,1080},{2400,1080},{960,540},{1080,1920}}) for (float dp:new float[]{1.5f,2,2.5f,3})
            for (float part:new float[]{0,.18f,.32f,.7f}) for (int corner=0;corner<5;++corner) for (float wide:new float[]{1,1.3f}) for (boolean shown:new boolean[]{true,false})
                for (EnemyState.Enemy one:new EnemyState.Enemy[]{full,unknown,sample(EnemyState.BOSS_BAR,500000,5,10)}) {
                    if (size[1]/dp<300 || size[0]/dp<400) continue; // smaller than any phone in landscape
                    float side=part*Math.min(size[0],size[1]), l=corner%2==0 ? 8 : size[0]-side-8, t=corner<2 ? 8 : corner<4 ? size[1]-side-8 : (size[1]-side)/2;
                    Java2D pen=new Java2D(scratch,title); pen.wide=wide; EnemyPanel p=new EnemyPanel();
                    p.layout(one,1,2,true,size[0],size[1],l,t,side,shown,dp); p.draw(pen,dp);
                    String where=size[0]+"x"+size[1]+" dp "+dp+" side "+part+" corner "+corner+" shown "+shown+" font "+wide+" npc "+one.npc;
                    check(pen.minX>=0 && pen.minY>=0 && pen.maxX<=size[0] && pen.maxY<=size[1],"off the screen: "+where+" ["+pen.minX+" "+pen.minY+" "+pen.maxX+" "+pen.maxY+"]");
                    check(pen.minX>=p.left-1 && pen.maxX<=p.left+p.width+1 && pen.maxY<=p.top+p.height+1,"outside the panel: "+where);
                    if (shown && side>0 && size[0]-side-8-24*dp>=140*dp) check(p.left>=l+side || p.left+p.width<=l || p.top>=t+side || p.top+p.height<=t,"over the mini map: "+where);
                    ++cases;
                }
        if (args.length>2) {
            File dir=new File(args[2]); dir.mkdirs();
            preview(new File(dir,"lock.png"),title,sample(EnemyState.LOCK,102000,143,212,drop("Blood Vial",80000,1,2),drop("Quicksilver Bullets",60000,2,2),drop("Blood Stone Shard",40000,1,2)),2,3,true);
            preview(new File(dir,"many.png"),title,sample(EnemyState.LOCK,2720,820,1200,many),2,3,true);
            preview(new File(dir,"nomap.png"),title,sample(EnemyState.HIT,113000+1000,80,300,drop("Blood Vial",80000,1,0)),1,1,false);
        }
        System.out.println("enemy panel tests passed ("+cases+" layouts)");
    }
}
