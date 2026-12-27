package com.ducvd89.bloodborne;

import java.awt.Color;
import java.awt.Graphics2D;
import java.awt.RenderingHints;
import java.awt.geom.Path2D;
import java.awt.image.BufferedImage;
import java.io.File;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;

/** The enemy panel without Android: EnemyState reads the file tests/test_enemy.cpp left (BB_ENEMY_TEST_DUMP), and the panel stays on
 *  the screen, clear of the mini map, at many sizes. With a picture as the second argument it draws the panel over it.
 *  Usage: EnemyPanelTest <enemy.shm> [background.png|-] [out.png] [unit] */
public final class EnemyPanelTest {
    static void check(boolean ok,String what) { if (!ok) throw new AssertionError(what); }

    static final class Java2D implements EnemyPanel.Pen {
        final Graphics2D g; Path2D.Float path=new Path2D.Float(Path2D.WIND_NON_ZERO); int fills;
        Java2D(BufferedImage image) {
            g=image.createGraphics();
            g.setRenderingHint(RenderingHints.KEY_ANTIALIASING,RenderingHints.VALUE_ANTIALIAS_ON);
            g.setRenderingHint(RenderingHints.KEY_STROKE_CONTROL,RenderingHints.VALUE_STROKE_PURE);
        }
        @Override public void move(float x,float y) { path.moveTo(x,y); }
        @Override public void line(float x,float y) { path.lineTo(x,y); }
        @Override public void close() { path.closePath(); }
        @Override public void fill(int color) { g.setColor(new Color(color,true)); g.fill(path); path=new Path2D.Float(Path2D.WIND_NON_ZERO); ++fills; }
    }

    static void places() {
        int n=0, under=0, beside=0;
        for (int[] screen:new int[][]{{1920,1080},{2400,1080},{1280,720},{1080,1920},{3120,1440},{1024,768}}) for (float dp:new float[]{1.5f,2,2.5f,3,3.5f}) for (float size:new float[]{.85f,1,1.2f})
            for (float side:new float[]{0,.2f,.32f,.5f}) for (int corner=0;corner<4;++corner) for (boolean shown:new boolean[]{true,false}) {
                int w=screen[0], h=screen[1]; float s=side*Math.min(w,h), gap=6*dp, ml=(corner&1)==0 ? w-s-16 : 16, mt=(corner&2)==0 ? 16 : h-s-16;
                EnemyPanel p=new EnemyPanel();
                p.measure(w,h,ml,mt,s,shown,dp,size);
                check(p.unit>=8 && p.roomWidth>=p.unit*25.5f && p.roomWidth<=w && p.roomHeight>0 && p.roomHeight<=h,"the room");
                for (float tall:new float[]{12,24,30,39,60}) {
                    float pw=p.unit*25.5f, ph=Math.min(tall*p.unit,p.roomHeight);
                    p.place(pw,ph);
                    check(p.scale==1 && p.left>=0 && p.top>=0 && p.left+pw<=w && p.top+ph<=h,"on the screen: "+w+"x"+h+" "+p.left+","+p.top+" "+pw+"x"+ph);
                    boolean over=shown && s>0 && p.left<ml+s && ml<p.left+pw && p.top<mt+s && mt<p.top+ph;
                    if (shown && s>0) { if (over) check((corner&2)!=0 || w<h,"over the mini map: "+w+"x"+h+" dp "+dp+" side "+side+" corner "+corner); else if (p.top>=mt+s) ++under; else ++beside; }
                    ++n;
                }
            }
        System.out.println(n+" places, "+under+" under the mini map, "+beside+" beside it");
    }

    public static void main(String[] args) throws Exception {
        places();
        File copy=File.createTempFile("enemy",".shm"); Files.write(copy.toPath(),Files.readAllBytes(new File(args[0]).toPath()));
        EnemyState s=new EnemyState(copy);
        check(s.poll() && s.mapped && s.state==EnemyState.READING && s.count>1000 && s.width==459 && s.height>500 && s.height<=704,"the native file: "+s.count+" "+s.width+"x"+s.height);
        check((s.colors[0]>>>24)>200 && (s.colors[0]&0xffffff)==0x0c0a0a,"colours");
        for (int i=0;i<s.count*6;i+=2) check(s.corners[i]>=0 && s.corners[i]<=s.width && s.corners[i+1]>=0 && s.corners[i+1]<=s.height,"corners");
        check(!s.poll(),"nothing new");
        int all=s.count;
        try (RandomAccessFile f=new RandomAccessFile(copy,"rw")) {
            ByteBuffer b=ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN); f.seek(8); f.readFully(b.array()); int seq=b.getInt(0);
            java.util.function.BiConsumer<Integer,Integer> put=(at,v) -> { try { b.putInt(0,v); f.seek(at); f.write(b.array()); } catch (java.io.IOException e) { throw new RuntimeException(e); } };
            put.accept(16,0); put.accept(8,seq+1); check(!s.poll() && s.count==all,"being written");
            put.accept(8,seq+2); check(s.poll() && s.count==0,"gone");
            put.accept(16,1<<30); put.accept(8,seq+4); check(s.poll() && s.count==EnemyState.MAX_TRIS,"never past its end");
            put.accept(16,all); put.accept(8,seq+6); check(s.poll() && s.count==all,"back");
        }
        BufferedImage image=args.length>1 && !args[1].equals("-") ? javax.imageio.ImageIO.read(new File(args[1])) : new BufferedImage(1920,1080,BufferedImage.TYPE_INT_RGB);
        Java2D pen=new Java2D(image);
        EnemyPanel p=new EnemyPanel(); float side=.32f*1080; p.measure(1920,1080,1920-side-16,16,side,true,2.5f,1);
        check(p.unit==18 && p.roomWidth==460,"the room of the test's file: "+p.unit+" "+p.roomWidth+"x"+p.roomHeight);
        p.place(s.width,s.height); pen.g.translate(Math.round(p.left),Math.round(p.top));
        long from=System.nanoTime(); EnemyPanel.draw(s,pen); double ms=(System.nanoTime()-from)/1e6;
        System.out.printf("%d triangles, %d shapes, %.1f ms; %dx%d at %d,%d%n",s.count,pen.fills,ms,(int)s.width,(int)s.height,Math.round(p.left),Math.round(p.top));
        if (args.length>2) javax.imageio.ImageIO.write(image,"png",new File(args[2]));
        s.close(); copy.delete();
        System.out.println("enemy panel app side: passed");
    }
}
