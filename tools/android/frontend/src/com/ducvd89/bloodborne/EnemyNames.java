package com.ducvd89.bloodborne;

import java.util.HashMap;
import java.util.Map;

/** Names for enemies the game itself has no text for (its own names cover bosses, summons and invaders only): the
 *  character models as listed on the Souls Modding Wiki (https://soulsmodding.com/doku.php?id=bb-refmat:character-list), spelling
 *  corrected. The model is in the enemy's NpcParam id: 102000 is c1020, and the chalice dungeons' 10200080 is c2000
 *  (id / 100, last four digits); a variant without its own entry (c3015) has the name of its family (c3010). */
final class EnemyNames {
    private EnemyNames() {}
    private static final Map<Integer,String> MODELS=new HashMap<>();
    static {
        String all="1000 Wolf Beast;1001 Wolf Beast (Skeletal);1008 Moon Wolf Beast;1010 Loran Cleric;1020 Huntsman;1030 Brick Troll;1040 Skeletal Puppet;"
            +"1050 Chime Maiden;1060 Brainsucker;1070 Celestial Child;1080 Skeletal Soldier;1090 Cloaked Beast Patient;1091 Beast Patient;1095 Beast Patient;"
            +"1100 Rat;1110 Nightmare Apostle;1115 Nightmare Apostle (Patches);1120 Rotted Corpse;1130 Labyrinth Ritekeeper;1140 Hunting Dog;1150 Blood Gel;"
            +"1160 Keeper's Hunting Dog;1170 Carrion Crow;1171 Carrion Crow (Dog Face);1180 Wandering Nightmare;1190 Wandering Nightmare;1210 Gravekeeper Scorpion;"
            +"1212 Scorpion;1220 Cainhurst Gargoyle;1230 Labyrinth Mole;1240 Hunting Dog (Shaggy);1241 Hunting Dog (Crow Face);1250 Greater Viper Pit;"
            +"1260 Viper Pit Hatchling;1270 Maneater Boar;1290 Cloaked Beast Patient;1300 Nightmare Apostle;1400 Nightmare Apostle (Rom Face);"
            +"2000 Executioner;2010 Watcher's Gravedigger;2020 Snatcher;2030 Tomb Guardian;2040 Skeletal Puppet;2050 Mad One;2060 Cainhurst Hunter;"
            +"2070 Enlarged Head Doll;2080 Pilgrim;2090 Blood-starved Beast;2100 Witch of Hemwick;2110 Garden of Eyes;2120 Shadow of Yharnam;"
            +"2121 Shadow of Yharnam (Snake);2130 Bloodlicker;2150 Silver Lady;2160 Bone Ash Hunter;2170 Vermin Host;2180 Abhorrent Beast;2190 Hateful Maggot;"
            +"2250 Mergo's Attendant;2260 Mergo's Chief Attendant;2300 Martyr Logarius;2310 Martyr Logarius;2320 Martyr Logarius;2330 Cainhurst Servant;"
            +"2400 Giant Lost Child;2500 Small Celestial Emissary;2510 Ebrietas, Daughter of the Cosmos;2520 Celestial Larva;2530 Fluorescent Flower;"
            +"2540 Large Crawler;2550 Crawler;2560 Winter Lantern;2570 Celestial Emissary;2600 Large Huntsman;2610 Hemwick Grave Woman;"
            +"2620 Wheelchair Huntsman;2630 Huntsman (Transformed);2640 Brick Troll;2700 Church Servant;2710 Father Gascoigne;2720 Father Gascoigne (Beast);"
            +"2730 Chapel Giant;2740 Slime Scholar;2910 Skeleton (Scimitar);3000 Labyrinth Ritekeeper;3010 Pthumerian Undead;3020 Tomb Guardian;3030 Mad One;"
            +"3040 Merciless Watcher;3050 Pthumerian Descendant;3060 Yharnam, Pthumerian Queen;3100 Cramped Casket;3110 Evil Spirit;3120 Evil Labyrinth Spirit;"
            +"3130 Undead Giant;4000 Nightmare Huntsman;4010 Nightmare Executioner;4020 Enlarged Head Patient;4021 Enlarged Head;4022 Enlarged Head;4025 Enlarged Head;"
            +"4030 Living Failure;4040 Fishwitch;4050 Lightning Summoner;4060 Shark-Giant;4070 Orphan of Kos (Shell);4080 Deep Sea Hound;4090 Snail Woman;"
            +"4100 Blood Dobermann;4110 Nightmare Huntsman;4120 Enlarged Head Patient;4130 Bloodlicker;4140 Cloaked Beast Patient;4150 Enlarged Head Patient;"
            +"4160 Enlarged Head;4500 Laurence, the First Vicar;4510 Ludwig, the Holy Blade;4511 Ludwig's Head;4515 Ludwig's Head;"
            +"4520 Lady Maria of the Astral Clocktower;4530 Kos Parasite;4540 Orphan of Kos;4550 Orphan of Kos;4560 Orphan of Kos;5000 Cleric Beast;"
            +"5010 Watchdog of the Old Lords;5020 Vicar Amelia;5030 Giant Snake;5031 Snake;5032 Snake;5033 Snake;5034 Snake;5040 Abhorrent Beast;"
            +"5060 Cainhurst Horse;5070 The One Reborn;5080 Darkbeast Paarl;5090 Bloodletting Beast;5100 Rom, the Vacuous Spider;5110 Great One Beast;5120 Amygdala;"
            +"5130 Master Willem;5140 Amygdala;5150 Mensis Brain;5160 Mensis Brain;5400 Moon Presence;5410 Moon Presence;5420 Moon Presence;5510 Mergo's Wet Nurse;"
            +"7500 Beast-possessed Soul;8030 Plain Doll;8040 Gehrman;8050 Gehrman, the First Hunter;8060 Micolash, Host of the Nightmare;8070 Yharnam, Pthumerian Queen;"
            +"9000 Messengers;9020 Messengers;9990 Hunter";
        for (String one:all.split(";")) { int gap=one.indexOf(' '); MODELS.put(Integer.parseInt(one.substring(0,gap)),one.substring(gap+1)); }
    }

    static int model(int npcParam) { return npcParam<0 ? -1 : npcParam/100%10000; }

    /** game: the game's own name ("" when it has none); npcParam: -1 when its row was not found. */
    static String of(String game,int npcParam) {
        if (!game.isEmpty()) return game;
        if (npcParam<0) return "Unknown enemy";
        int model=model(npcParam);
        String name=MODELS.get(model);
        if (name==null) name=MODELS.get(model/10*10);
        if (name!=null) return name;
        return model<1000 ? "Hunter or townsperson" : "Enemy c"+model; // people share the player's model, c0000
    }
}
