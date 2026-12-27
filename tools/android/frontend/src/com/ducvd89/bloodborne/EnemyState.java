package com.ducvd89.bloodborne;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;
import java.util.Locale;

/** The enemy the player is locked on to, as the game process publishes it in bbport/enemy.shm (BB_ENEMY_FILE; the layout is at
 *  the top of src/runtime_enemy.c). Read like atlas.shm (AtlasState): mapped read only, with its sequence number. Main thread only. */
final class EnemyState {
    static final int SIZE=4096, NAME_AT=128, NAME_SIZE=96, DROPS_AT=256, DROP_SIZE=96, DROP_NAME_AT=20;
    static final int NONE=0, LOCK=1, HIT=2, BOSS_BAR=3;
    static final int MISMATCH=0, SEARCHING=1, KNOWN=2;
    static final int PARAMS=1, BOSS=2, DROPS=4;
    static final int TAKEN=1, LUCK=2, ONCE=4;

    static final class Drop {
        String name; int item, category, chance, lot, count, flags; // chance in millionths
        boolean is(int flag) { return (flags&flag)!=0; }
    }
    /** One enemy (never changed after it was read). */
    static final class Enemy {
        int source, npc, hp, maxHp, handle, flags, physical, slash, blunt, thrust, arcane, fire, bolt, poise, echoes;
        final int[] resist=new int[4];
        String name=""; Drop[] drops=new Drop[0];
        boolean is(int flag) { return (flags&flag)!=0; }
    }

    boolean mapped; int search, confirmed, tick;
    Enemy enemy; // null: none

    private final File file;
    private ByteBuffer map; private FileChannel channel; private Object key; private long lastOpen;
    private final byte[] bytes=new byte[SIZE], last=new byte[SIZE];

    EnemyState(File file) { this.file=file; }

    void reset() { close(); lastOpen=0; mapped=false; enemy=null; search=0; confirmed=0; tick=0; Arrays.fill(last,(byte)0); }
    void close() {
        map=null; key=null;
        if (channel!=null) { try { channel.close(); } catch (IOException ignored) {} channel=null; }
    }

    /** Reads the file when it can. True when what it says (not only its tick) changed. */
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
        for (int attempt=0;attempt<8;++attempt) {
            int seq=map.getInt(8);
            if ((seq&1)!=0) continue;
            for (int i=0;i<SIZE;i+=8) putLong(bytes,i,map.getLong(i));
            if (map.getInt(8)!=seq) continue;
            return take();
        }
        return false; // the game was writing every time: the next poll
    }
    private static void putLong(byte[] to,int at,long v) { for (int i=0;i<8;++i) to[at+i]=(byte)(v>>>(8*i)); }

    private boolean open() {
        try {
            if (!file.isFile() || file.length()<SIZE) return false;
            FileChannel c=FileChannel.open(file.toPath(),StandardOpenOption.READ);
            ByteBuffer b=c.map(FileChannel.MapMode.READ_ONLY,0,SIZE).order(ByteOrder.LITTLE_ENDIAN);
            if (b.getInt(0)!=0x4e454242 || b.getInt(4)!=1) { c.close(); return false; }
            channel=c; map=b;
            try { key=Files.readAttributes(file.toPath(),BasicFileAttributes.class).fileKey(); } catch (IOException | RuntimeException e) { key=null; }
            return true;
        } catch (IOException | RuntimeException e) { return false; }
    }

    private boolean take() {
        ByteBuffer b=ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        tick=b.getInt(16);
        b.putInt(8,0); b.putInt(16,0); // the sequence number and the tick always move
        boolean was=mapped; mapped=true;
        if (was && Arrays.equals(bytes,last)) return false;
        System.arraycopy(bytes,0,last,0,SIZE);
        search=b.getInt(20); confirmed=b.getInt(24);
        int source=b.getInt(12);
        if (source==NONE) { enemy=null; return true; }
        Enemy e=new Enemy();
        e.source=source; e.npc=b.getInt(28); e.hp=b.getInt(32); e.maxHp=b.getInt(36); e.handle=b.getInt(40); e.flags=b.getInt(44);
        e.physical=b.getShort(48)&0xffff; e.slash=b.getShort(50); e.blunt=b.getShort(52); e.thrust=b.getShort(54);
        e.arcane=b.getShort(56)&0xffff; e.fire=b.getShort(58)&0xffff; e.bolt=b.getShort(60)&0xffff;
        for (int i=0;i<4;++i) e.resist[i]=b.getShort(62+i*2)&0xffff;
        e.poise=b.getShort(70); e.echoes=b.getInt(72);
        e.name=string(NAME_AT,NAME_SIZE);
        int n=Math.max(0,Math.min(b.getInt(80),(SIZE-DROPS_AT)/DROP_SIZE));
        e.drops=new Drop[n];
        for (int i=0;i<n;++i) {
            int at=DROPS_AT+i*DROP_SIZE; Drop d=new Drop();
            d.item=b.getInt(at); d.category=b.getInt(at+4); d.chance=b.getInt(at+8); d.lot=b.getInt(at+12);
            d.count=b.get(at+16)&0xff; d.flags=b.get(at+17)&0xff;
            d.name=string(at+DROP_NAME_AT,DROP_SIZE-DROP_NAME_AT);
            if (d.name.isEmpty()) d.name=kind(d.category)+" #"+d.item;
            e.drops[i]=d;
        }
        enemy=e;
        return true;
    }
    private String string(int at,int room) {
        int n=0; while (n<room && bytes[at+n]!=0) ++n;
        return new String(bytes,at,n,StandardCharsets.UTF_8);
    }
    private static String kind(int category) {
        return category==0 ? "Weapon" : category==1 ? "Attire" : category==4 ? "Item" : category==8 ? "Blood gem or rune" : "Item type "+category;
    }

    /** 0.5 %, 12 %, 100 %: one decimal below 10. */
    static String percent(int millionths) {
        double p=millionths/10000.0;
        if (p>0 && p<0.05) return "<0.1%";
        return p<9.95 && Math.abs(p-Math.rint(p))>=0.05 ? String.format(Locale.ROOT,"%.1f%%",p) : Math.round(p)+"%";
    }
}
