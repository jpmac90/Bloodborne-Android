package com.ducvd89.bloodborne;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.BasicFileAttributes;

/** The enemy panel as the game process drew it, in bbport/enemy.shm (BB_ENEMY_FILE; the layout is at the top of src/enemy/host.cpp):
 *  coloured triangles in pixels. Read like atlas.shm (AtlasState): mapped read only, with its sequence number. Main thread only. */
final class EnemyState {
    static final int SIZE=118784, TRIS_AT=64, TRI_SIZE=28, MAX_TRIS=4096;
    static final int MISMATCH=0, READING=1;

    boolean mapped; int state;
    int count; float width, height; // triangles (0: no enemy) and the panel's size
    final float[] corners=new float[MAX_TRIS*6]; // x, y of three corners each
    final int[] colors=new int[MAX_TRIS]; // ARGB

    private final File file;
    private ByteBuffer map; private FileChannel channel; private Object key; private long lastOpen; private int lastSeq;
    private final byte[] bytes=new byte[SIZE]; private final ByteBuffer read=ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);

    EnemyState(File file) { this.file=file; }

    void reset() { close(); lastOpen=0; mapped=false; state=0; count=0; }
    void close() {
        map=null; key=null;
        if (channel!=null) { try { channel.close(); } catch (IOException ignored) {} channel=null; }
    }

    /** Reads the file when it can. True when the panel changed. */
    boolean poll() {
        long now=System.nanoTime();
        if (map==null) {
            if (lastOpen!=0 && now-lastOpen<1_000_000_000L) return false; // retried every second
            lastOpen=now;
            if (!open()) return false;
        } else if (now-lastOpen>2_000_000_000L) {
            lastOpen=now; // a new game process makes a new file
            try {
                Object k=Files.readAttributes(file.toPath(),BasicFileAttributes.class).fileKey();
                if (k!=null && key!=null && !k.equals(key)) { reset(); return true; }
            } catch (IOException | RuntimeException ignored) {}
        }
        for (int attempt=0;attempt<4;++attempt) {
            int seq=map.getInt(8);
            if ((seq&1)!=0) continue;
            if (mapped && seq==lastSeq) return false;
            int n=Math.max(0,Math.min(map.getInt(16),MAX_TRIS)), size=TRIS_AT+n*TRI_SIZE;
            for (int i=0;i<size;i+=8) read.putLong(i,map.getLong(i));
            if (map.getInt(8)!=seq) continue;
            lastSeq=seq;
            take(n);
            return true;
        }
        return false; // the game was writing every time: the next poll
    }

    private boolean open() {
        try {
            if (!file.isFile() || file.length()<SIZE) return false;
            FileChannel c=FileChannel.open(file.toPath(),StandardOpenOption.READ);
            ByteBuffer b=c.map(FileChannel.MapMode.READ_ONLY,0,SIZE).order(ByteOrder.LITTLE_ENDIAN);
            if (b.getInt(0)!=0x4e454242 || b.getInt(4)!=3) { c.close(); return false; }
            channel=c; map=b;
            try { key=Files.readAttributes(file.toPath(),BasicFileAttributes.class).fileKey(); } catch (IOException | RuntimeException e) { key=null; }
            return true;
        } catch (IOException | RuntimeException e) { return false; }
    }

    private void take(int n) {
        mapped=true; state=read.getInt(12);
        width=read.getFloat(20); height=read.getFloat(24);
        if (!(width>0 && width<8192 && height>0 && height<8192)) n=0;
        for (int i=0;i<n;++i) {
            int at=TRIS_AT+i*TRI_SIZE;
            for (int k=0;k<3;++k) { corners[i*6+k*2]=read.getFloat(at+k*4); corners[i*6+k*2+1]=read.getFloat(at+12+k*4); }
            int rgba=read.getInt(at+24);
            colors[i]=rgba>>>8|rgba<<24;
        }
        count=n;
    }
}
