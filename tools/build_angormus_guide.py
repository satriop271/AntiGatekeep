#!/usr/bin/env python3
"""Generates Plugins/ZonePathRadar/resources/leveling_guide_angormus.tsv
based on Angormus's PoE 2 Acts 1-4 speedrun guide (routing, skips, boss tricks,
buffs, rewards & vendor breakpoints — layout/wall-hug directions stripped for radar).
"""

from pathlib import Path

# Each zone visit: (act, area_ids, zone_name, [(optional, reward, text), ...])
VISITS = [
    # ===================== ACT 1 =====================
    (1, "G1_1", "The Riverbank", [
        (0, "", "Skip: If wounded man drops 1H martial, leave in inv -> Respawn at CP to dupe"),
        (0, "", "Kill Bloated Miller (stand in nook behind him; ID drops before selling)"),
        (0, "", "Enter Clearfell Encampment"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "Skill Gem", "Talk to Renly: Skill Gem"),
        (0, "", "Enter Clearfell"),
    ]),
    (1, "G1_2", "Clearfell", [
        (1, "Skill Gem", "Mysterious Campsite [CP]: Lv1 Skill Gem chest"),
        (0, "+10% Cold Res", "Kill Beira [CP] (+10% permanent Cold Resistance)"),
        (0, "", "Route: Skip Mud Burrow for now -> push into Grelwood FIRST"),
        (0, "", "Enter The Grelwood"),
    ]),
    (1, "G1_4", "The Grelwood", [
        (0, "", "Tag Tree [WP] + Grim Tangle [WP]"),
        (1, "Support Gem", "Witch Hut [CP]: Cauldron = Medium Flasks (Lv4); CP-reset rerolls Areagne"),
        (0, "", "Enter Grim Tangle (WP tag only) or Enter Mud Burrow (via Clearfell)"),
    ]),
    (1, "G1_6", "The Grim Tangle", [
        (0, "", "Just tag [WP] and leave -> Enter Mud Burrow (via Clearfell)"),
    ]),
    (1, "G1_3", "Mud Burrow", [
        (0, "Skill Gem", "Kill The Devourer -> [TP] Clearfell Encampment"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "Support Gem", "Talk to Renly: Support Gem | Ctrl+Shift+Click Una for Wisdom Scrolls"),
        (1, "", "Check vendors for MS boots / weapon upgrades"),
        (0, "", "Enter The Grelwood [WP]"),
    ]),
    (1, "G1_4", "The Grelwood", [
        (1, "Support Gem", "Kill Brambleghast (optional, Lv2 Support Gem) + ward Rune league"),
        (0, "", "Enter The Red Vale"),
    ]),
    (1, "G1_5", "The Red Vale", [
        (0, "", "Tip: Respawn at CP mid-zone to refill flasks"),
        (1, "Skill Gem", "Refined Arms = next-tier weapons | League = Lv2 Skill Gem"),
        (0, "", "Clear 3 Obelisks of Rust for 3 Runed Spikes -> [TP] Clearfell Encampment"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "", "Talk to Renly (Runed Spikes) | Check vendors"),
        (0, "", "Enter The Grelwood [WP]"),
    ]),
    (1, "G1_4", "The Grelwood", [
        (0, "", "Break 3 Runic Seals on the Tree"),
        (0, "", "Skip Una dialogue here -> instant [TP] Clearfell Encampment"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "", "Talk to Una (dodge-roll out of dialogue) -> [WP] Grim Tangle"),
    ]),
    (1, "G1_6", "The Grim Tangle", [
        (0, "", "Skip: Click Una -> dodge-roll into CP -> sprint through vines (skip song)"),
        (1, "Support Gem", "Kill Rotten Druid [CP] (Support Gem) | League = Skill Gem"),
        (0, "", "Enter Cemetery of the Eternals"),
    ]),
    (1, "G1_7", "Cemetery of the Eternals", [
        (0, "", "Manually click starting [WP] (does not auto-unlock)"),
        (1, "", "Ancient Ruin [CP]: Lazuli / Iron Ring"),
        (0, "", "Route: Do Tomb of the Consort FIRST (Lv9) so Mausoleum spawns Lv9 too"),
        (0, "", "Enter Tomb of the Consort"),
    ]),
    (1, "G1_9", "Tomb of the Consort", [
        (1, "Support Gem", "Haunted Treasure [CP]: Support Gem | League: Artificer's Orb"),
        (0, "", "Kill Asinia [CP] (avoid 4th-hit ground stomp) -> Enter Cemetery of the Eternals"),
    ]),
    (1, "G1_7", "Cemetery of the Eternals", [
        (0, "", "Tip: If Mausoleum was tagged at Lv8, Ctrl+Click for new Lv9 instance (ilvl 11 drops)"),
        (0, "", "Enter Mausoleum of the Praetor"),
    ]),
    (1, "G1_8", "Mausoleum of the Praetor", [
        (1, "Support Gem", "Forgotten Riches: Support Gem | League: Regal Orb"),
        (0, "", "Kill Draven [CP] -> CP-travel to entrance -> Enter Cemetery of the Eternals"),
    ]),
    (1, "G1_7", "Cemetery of the Eternals", [
        (0, "", "CP-travel to [WP], open Memorial Gate -> immediately Respawn at CP (skips rant)"),
        (0, "Skill Gem", "Kill Lachlann (stand between him & center to stop stomp/chilled sweep)"),
        (1, "", "Optional: [TP] town to sell / check MS boots (skip reviving Hooded One)"),
        (0, "", "Go straight into Hunting Grounds (skip Hooded One ring quest) -> Enter Hunting Grounds"),
    ]),
    (1, "G1_11", "Hunting Grounds", [
        (0, "+2 Weapon Pts", "Kill Crowbell [CP] (+2 pts; CP-reset after kill)"),
        (1, "Exalted", "League: Exalted | Ritual: Skill Gem | Dryad: Support Gem | Kill blue packs!"),
        (0, "", "Tag [CP] outside Freythorn entrance (don't enter yet) -> Enter Ogham Farmlands"),
    ]),
    (1, "G1_13_1", "Ogham Farmlands", [
        (0, "", "Skip: Slot Lv3 Pounce (talisman swap) to jump straight over mandatory blockage"),
        (0, "+2 Weapon Pts", "Una's Home [CP]: grab Una's Lute (+2 Weapon Swap Points)"),
        (1, "Skill Gem", "Crop Circle [CP]: cross middle for lieutenant (Lv4 Skill Gem)"),
        (0, "", "Enter Ogham Village"),
    ]),
    (1, "G1_13_2", "Ogham Village", [
        (0, "", "Grab Ogham Village [WP] -> [WP] Hunting Grounds (for Freythorn)"),
    ]),
    (1, "G1_11", "Hunting Grounds", [
        (0, "", "[CP]-travel to Freythorn entrance -> Enter Freythorn"),
    ]),
    (1, "G1_12", "Freythorn", [
        (0, "", "Clear 3 Rituals [CP] | Save flasks for 2-phase boss"),
        (1, "Support Gem", "League: Support Gem | Side outcroppings have rare basket chests"),
        (0, "+30 Spirit", "Kill King of the Mists [CP] (+30 Spirit + Lv4 Spirit Gem) -> [TP] Clearfell Encampment"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "+2 Weapon Pts", "Turn in Una's Lute (+2 pts) | Check vendors (Lv11 weapon + Una Greater Life Flask)"),
        (0, "", "Enter Ogham Village [WP]"),
    ]),
    (1, "G1_13_2", "Ogham Village", [
        (0, "Artificer's Orb", "Smithy [CP]: Renly's Tools + Chest (Artificer's + Blank Rune)"),
        (0, "", "Kill Executioner (dodge red slam)"),
        (0, "", "Skip: While loot drops, click lever -> dodge-roll out -> grab loot -> talk Leitis"),
        (0, "Skill Gem", "MUST talk to Leitis here (unlocks Lv5 Skill Gem in town)"),
        (0, "", "Enter The Manor Ramparts"),
    ]),
    (1, "G1_14", "The Manor Ramparts", [
        (1, "Support Gem", "Gallows [CP]: click rope from below (Support Gem) | League: Lv5 Skill"),
        (0, "", "Enter Ogham Manor"),
    ]),
    (1, "G1_15", "Ogham Manor", [
        (0, "", "Grab Ogham Manor [WP] -> [WP] Clearfell Encampment (quest turn-ins)"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "Skill Gem", "Turn in Leitis (Lv5 Skill Gem) + Renly's Tools (Salvage Bench + Rune)"),
        (1, "", "Check vendors"),
        (0, "", "Enter Ogham Manor [WP]"),
    ]),
    (1, "G1_15", "Ogham Manor", [
        (0, "", "Candlemass Skip: Tag Candlemass [CP] on F1 and skip him until AFTER Geonor"),
        (1, "", "Kill rares for ilvl 16 weapon mods | League: Alchemy Orb"),
        (0, "", "Floor 3: Kill Count Geonor (stay MIDDLE to skip poetry/mist; raise shield for beams)"),
        (0, "+20 Max Life", "40s Loot-Wait Skip: TP/vendor -> re-enter -> CP to Candlemass (+20 Life) -> back to Geonor loot"),
        (0, "", "Enter Clearfell Encampment"),
    ]),
    (1, "G1_town", "Clearfell Encampment", [
        (0, "", "Check vendors | Renly (trade Blank Rune if not done)"),
        (0, "", "Talk to Hooded One -> Enter Vastiri Outskirts"),
    ]),

    # ===================== ACT 2 =====================
    (2, "G2_1", "Vastiri Outskirts", [
        (0, "", "Skip Hooded One -> Esc + Alt+Click Zarka for Grand Flasks (Lv16)"),
        (1, "Support Gem", "Raided Camp [CP]: T2 Support Gem | League: Spirit Gem"),
        (0, "Skill Gem", "Kill Rathbreaker (Pounce Sun Clan mob to jump high ground; Lv5 Skill Gem) -> [TP]"),
        (0, "Skill Gem", "Talk to Zarka (Skill Gem) -> Enter Ardura Caravan"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "", "Skip: Tap Shambrin -> dodge-roll | Esc Asala | Ctrl+Click Hooded One to ID All"),
        (1, "", "Vendors: Hunt 15% MS boots, Shambrin weapons, flat armour shields"),
        (0, "", "Skip Halani Gates lore -> Desert Map -> Enter Mawdun Quarry"),
    ]),
    (2, "G2_10_1", "Mawdun Quarry", [
        (1, "Artificer's Orb", "Faridun War Cache [CP] (Pounce gap): Artificer's Orb | Danger: Forsaken Hulk wheels"),
        (0, "", "Enter Mawdun Mine"),
    ]),
    (2, "G2_10_2", "Mawdun Mine", [
        (0, "", "Elevator Skip: Immediately Respawn at CP on entry to teleport to bottom!"),
        (1, "Exalted", "League: Exalted | Guaranteed Essence of Insulation | CP-reset rerolls strongboxes"),
        (0, "Skill Gem", "Kill Rudja [CP] (never front of flamethrower; Lv6 Skill Gem) -> Esc Risu -> [TP]"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "", "Talk to Risu (ignore Asala marker) | Check vendors"),
        (0, "", "Desert Map -> Enter Traitor's Passage"),
    ]),
    (2, "G2_2", "Traitor's Passage", [
        (1, "Skill Gem", "Bell Chest [CP]: Lv6 Skill Gem"),
        (1, "", "Optional early ascend: Kill Balbala (Lv22 Djinn Barya) | Otherwise ascend at Deshar (Lv28)"),
        (0, "", "Enter The Halani Gates"),
    ]),
    (2, "G2_3", "The Halani Gates", [
        (0, "", "Gate Skip (SC): Summon Asala -> Pounce over gate -> Respawn at CP ahead"),
        (1, "", "L'im the Impaler = rare martial weapon | Impaled corpses = martial weapons | League: GCP"),
        (0, "", "Kill Jamanra (dodge-roll out of slam then walk back into center; clear scarabs)"),
        (0, "", "Instant [TP] Ardura Caravan as soon as 'Return to Caravan' pops"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "Skill Gem", "MUST talk to Zarka BEFORE moving Caravan (Lv7 Skill Gem) | Check vendors"),
        (0, "", "Route: Do Mastodon/Bone Pits BEFORE Keth so Kabala scales to Lv7 Skill Gem!"),
        (0, "", "Desert Map -> Enter Mastodon Badlands"),
    ]),
    (2, "G2_5_1", "Mastodon Badlands", [
        (0, "", "Tag Lightless Passage [WP]"),
        (1, "Support Gem", "Fossil [CP]: T2 Support Gem | Abyss: Gnawed Jawbone | Optional: Well of Souls"),
        (0, "", "Enter The Bone Pits"),
    ]),
    (2, "G2_5_2", "The Bone Pits", [
        (0, "", "Kill Hyenas (Sun Clan Relic) | Burst Ekbab [CP] (Mastodon Tusks) -> [TP] Caravan"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "Support Gem", "Talk to Zarka (T2 Support Gem) | Check vendors"),
        (0, "", "Desert Map -> Enter Keth"),
    ]),
    (2, "G2_4_1", "Keth", [
        (0, "", "Kill Serpents (Kabala Relic)"),
        (1, "", "Secret Amulet chest (2 arena stairs; CP-reset after grabbing)"),
        (0, "+2 Weapon Pts", "Kill Kabala [CP] (+2 Weapon Swap Pts + scaled Lv7 Skill Gem) -> CP-reset"),
        (0, "", "Enter The Lost City"),
    ]),
    (2, "G2_4_2", "The Lost City", [
        (1, "Spirit Gem", "Tomb [CP]: Lv7 Spirit Gem | Gallery Scarab: Jewel"),
        (0, "", "Enter Buried Shrines"),
    ]),
    (2, "G2_4_3", "Buried Shrines", [
        (1, "Jeweller's Orb", "Guaranteed Lesser Jeweller's Orb (4L) + T2 Support Gem (statues) + Elem Offering"),
        (0, "", "Halani Skip: Stand far edge of bed -> Esc x2 -> burn Water Goddess instantly"),
        (0, "", "Kill Azarian -> Talk Halani (Cinder + Essence) -> [TP] Ardura Caravan"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "Support Gem", "Talk to Zarka (T2 Support Gem) | Check vendors"),
        (0, "", "Desert Map -> Enter Valley of the Titans"),
    ]),
    (2, "G2_6", "Valley of the Titans", [
        (0, "", "Activate 3 Seals + Relic Altar [WP] (+1 Charm Slot; pick Charm Charges Gained)"),
        (1, "", "1 canyon has guaranteed Essence of Enhancement"),
        (0, "", "Walk beneath/next to Titan Grotto to open -> Enter The Titan Grotto"),
    ]),
    (2, "G2_7", "The Titan Grotto", [
        (1, "Rune", "Titan Sword [CP]: Lesser Iron Rune | League: Support Gem | Watch cold apparitions"),
        (0, "", "Kill Zalmarath (Safe Spot: stand RIGHT in his armpit) -> [TP] Ardura Caravan"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "Support Gem", "Clear 4x2 inv space -> Talk to Zarka (T2 Support Gem + Horn of the Vastiri)"),
        (0, "", "Desert Map: Halani Gates -> Sound the Horn -> Talk Asala -> Enter Deshar"),
    ]),
    (2, "G2_8", "Deshar", [
        (1, "Artificer's Orb", "Side-path near start [CP]: Artificer's Orb"),
        (0, "", "Watchful Twins (Lv28 Djinn Barya): Hug outside edge to pull 1 at a time!"),
        (0, "", "Grab Dekhara's Final Letter -> Enter Path of Mourning"),
    ]),
    (2, "G2_9_1", "Path of Mourning", [
        (0, "", "Skip: Pounce/Leap Slam floor gaps | [WP] town if you want to ascend now"),
        (1, "Support Gem", "Shifting Vases / Hushed Urn [CP]: T2 Support Gem + 4 rare chests"),
        (0, "", "Enter The Spires of Deshar"),
    ]),
    (2, "G2_9_2", "The Spires of Deshar", [
        (0, "+10% Light Res", "Sisters of Garukhan [CP]: +10% Light Res (watch Kinara lightning!)"),
        (0, "", "Kill Tor Gul (never tank flame breath) -> [TP] Ardura Caravan"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "+2 Weapon Pts", "Show Final Letter ONLY to Shambrin (+2 Weapon Swap Points)"),
        (0, "", "Talk Zarka (with Lv28 Barya in inv) + Asala -> Desert Map -> Enter Trial of the Sekhemas"),
    ]),
    (2, "G2_13|Sanctum_1|Sanctum_1_Foyer_1", "Trial of the Sekhemas", [
        (0, "", "Click Relic Altar (Balbala free relic -> Augment it) | Insert Lv28 Djinn Barya"),
        (0, "", "Rooms: Prioritize Keys, Hourglass, Chalice, Ritual (faster than Gauntlet)"),
        (0, "", "Escape: don't click 1st crystal | Open blue/Relic/Royal chests (Honour Res)"),
        (0, "Ascendancy", "Kill Rattlecage -> Ascend -> [TP] Ardura Caravan (Trial portal goes to foyer)"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (1, "", "Check vendors | XP Check: aim Lv28-29 by end of Act 2"),
        (0, "", "Desert Map -> Enter The Dreadnought"),
    ]),
    (2, "G2_11|G2_12", "The Dreadnought", [
        (0, "Skill Gem", "Clear through Dreadnought -> Dreadnought Vanguard (guaranteed Lv8 Skill Gem)"),
        (0, "", "Kill Jamanra (raise shield or dodge-roll through barrage) -> Talk Asala -> [TP]"),
    ]),
    (2, "G2_town", "Ardura Caravan", [
        (0, "", "Talk to Hooded One (wait for 'talk to Asala') -> Char Select skip walk"),
        (0, "", "Talk Asala -> Esc dialogue -> Enter Sandswept Marsh"),
    ]),

    # ===================== ACT 3 =====================
    (3, "G3_1", "Sandswept Marsh", [
        (1, "Skill Gem", "Kill Rootdredge (Lv9 Skill Gem) | League: Lv3 Support Gem"),
        (1, "Jeweller's Orb", "Azak Camp [CP]: kill 2 lieutenants -> Lesser Jeweller's Orb"),
        (0, "", "Enter Ziggurat Encampment"),
    ]),
    (3, "G3_town", "Ziggurat Encampment", [
        (0, "", "Oswald Skip: Click Oswald to start walk -> exit to Char Select & reload"),
        (1, "", "Check Servi for flask upgrades | Check vendors"),
        (0, "", "Enter Jungle Ruins"),
    ]),
    (3, "G3_3", "Jungle Ruins", [
        (0, "", "Grab [CP]+[WP] (skip Alva)"),
        (0, "+2 Weapon Pts", "Kill Mighty Silverfist [CP] (+2 pts + Lv9 Skill Gem; CP-reset if bad adds)"),
        (0, "", "Enter The Venom Crypts"),
    ]),
    (3, "G3_4", "The Venom Crypts", [
        (1, "Support Gem", "Priesthood Crypt [CP]: T3 Support Gem | Abyss: Gnawed Collarbone (save for pre-maps)"),
        (0, "", "Corpse [CP] for Venom Vial -> use arena exit -> Enter Jungle Ruins"),
    ]),
    (3, "G3_3", "Jungle Ruins", [
        (0, "", "Enter Infested Barrens (right next to Venom exit)"),
    ]),
    (3, "G3_2_1", "Infested Barrens", [
        (1, "", "Camp chest [CP]: boots | Tip: Open Passive Tree then Gem Menu to swap gems paused"),
        (0, "", "Enter Chimeral Wetlands"),
    ]),
    (3, "G3_5", "Chimeral Wetlands", [
        (0, "", "Route: Skip early town TP -> do Trial of Chaos NOW, batch Venom+Ignagduk turn-in later"),
        (1, "Skill Gem", "League: Lv9 Skill Gem"),
        (0, "Skill Gem", "Kill Chimera [CP] (damage pillar when perched; Lv9 Skill Gem + Trial Key)"),
        (0, "", "Tag Jiquani's Machinarium [WP] (don't clear yet) -> Enter The Temple of Chaos"),
    ]),
    (3, "G3_6_1", "Jiquani's Machinarium", [
        (0, "", "Just tag [WP] and leave -> Enter The Temple of Chaos [WP]"),
    ]),
    (3, "G3_10_Airlock|G3_10", "The Trial of Chaos", [
        (0, "", "XP Breakpoint: Zone is Lv38 -> enter at Lv32+ | Ctrl+Click Ultimatum to start"),
        (0, "", "Tips: Check minimap for elevator stragglers; kill rares to cut wave timer; avoid Corrupted Blood"),
        (0, "Ascendancy", "Defeat Boss -> click Altar of Ascendancy -> [WP] Jiquani's Machinarium"),
    ]),
    (3, "G3_6_1", "Jiquani's Machinarium", [
        (0, "", "Skip: Pounce/Leap over road blockages | WARNING: CP-reset/death/leave drops Soul Cores!"),
        (0, "+10% Fire Res", "Kill Blackjaw [CP] (+10% permanent Fire Res)"),
        (0, "", "Use Soul Cores on altar + locked exit -> Enter Jiquani's Sanctum"),
    ]),
    (3, "G3_6_2", "Jiquani's Sanctum", [
        (0, "", "Skip Alva | Core Trick: CP-reset near generator if no core nearby to respawn one close"),
        (1, "", "Guaranteed Vaal Orb altar in middle"),
        (0, "Skill Gem", "Activate 2 generators -> CP to start -> Kill Zicoatl (Lv10 Skill Gem) -> [WP] Jungle Ruins"),
    ]),
    (3, "G3_3", "Jungle Ruins", [
        (0, "", "Activate Stone Altar -> Enter The Matlan Waterways"),
    ]),
    (3, "G3_2_2", "The Matlan Waterways", [
        (0, "", "Tips: Step/Leap over pressure plates; aim SLIGHTLY ABOVE raised bridges to Pounce up"),
        (1, "Spirit Gem", "League: Lv10 Spirit Gem | Vile Ward [CP]: caster weapon | Corpse [CP]: rare belt"),
        (0, "", "Canal Lever Skip: Start pulling lever -> spam-click Ziggurat portal to skip drain anim!"),
        (0, "", "CP-travel to [WP] -> Enter The Azak Bog"),
    ]),
    (3, "G3_7", "The Azak Bog", [
        (1, "", "Light Flameskin Pyres (+25% Fire Res) | Lv36 breakpoint: equip Lv10 Skill Gems"),
        (0, "+30 Spirit", "Kill Ignagduk [CP] (+30 Spirit + Spear) -> [TP] Ziggurat Encampment"),
    ]),
    (3, "G3_town", "Ziggurat Encampment", [
        (0, "Artificer's Orb", "Servi: Venom reward (+25% Stun Threshold) + Spear (Artificer's + Thawing Charm)"),
        (0, "", "WP Skip: Take your TP back to Azak Bog to use WP OR talk Alva"),
        (0, "", "Talk to Alva -> Unequip chest armor on stairs (-5% MS) -> Enter The Drowned City"),
    ]),
    (3, "G3_8", "The Drowned City", [
        (0, "", "Dodge Drowning Orbs (instakill) | Route: Run Molten Vault IMMEDIATELY -> Enter The Molten Vault"),
    ]),
    (3, "G3_9", "The Molten Vault", [
        (0, "", "Skip Oswald | Grab 2 Frost Cores -> pull gate lever -> CP back to freeze lava BEFORE Mektul"),
        (1, "Support Gem", "Frozen lava chests: 1st = Lv3 Support Gem, 2nd = Rare Ruby Ring | League: Regal Orb"),
        (0, "", "Kill Mektul (kite away from molten gold) -> [TP] Ziggurat Encampment"),
    ]),
    (3, "G3_town", "Ziggurat Encampment", [
        (0, "Skill Gem", "Talk to Oswald: Skill Gem + Reforge Bench | Check vendors"),
        (0, "", "SC Return Skip: Re-enter [TP] -> Respawn at CP -> CP to Drowned City -> Enter Apex of Filth"),
    ]),
    (3, "G3_11", "The Apex of Filth", [
        (1, "", "3 Mushrooms -> Cauldron [CP] (quality flasks) | League: Vaal Orb"),
        (0, "", "Kill Queen of Filth (stand IN MELEE to stop roll-chaining; dodge fire shrooms)"),
        (0, "", "Stairs Skip: CP to Apex [WP] -> [WP] Drowned City (drops right by Kopec) -> Enter Temple of Kopec"),
    ]),
    (3, "G3_12", "The Temple of Kopec", [
        (0, "", "F2 Jump Skip: Pounce/Leap across blocked gap straight to Ketzuli"),
        (1, "Spirit Gem", "League: Lv11 Spirit Gem"),
        (0, "Skill Gem", "Kill Ketzuli (don't tank beam aftermath; Lv11 Skill Gem) -> Alva platform"),
        (0, "", "Alva TP Skip: [TP] Ziggurat Encampment as soon as Alva says 'her blood'"),
    ]),
    (3, "G3_town", "Ziggurat Encampment", [
        (0, "", "Enter Gateway -> Unequip chest armor on stairs (-5% MS) -> Enter Utzaal"),
    ]),
    (3, "G3_14", "Utzaal", [
        (0, "", "Kill Goliaths for Sacrificial Heart"),
        (1, "", "Side door rooms: 2 Gold Idols here + 2 in Aggorat = 20,000 gold"),
        (0, "", "Viper Napuatzi [CP]: Pounce into arena (wolf form) to skip RP walk -> Enter Aggorat"),
    ]),
    (3, "G3_16", "Aggorat", [
        (0, "", "XP Check: Target Lv39-40 | Grab mandatory Plaza [CP]"),
        (0, "+2 Weapon Pts", "Sacrificial Altar [CP]: stab Heart (+2 pts; CP-reset skips pack)"),
        (0, "", "CP-travel back after altar -> Enter The Black Chambers"),
    ]),
    (3, "G3_17", "The Black Chambers", [
        (1, "", "League: Vaal Orb | Tip: Respawn at Doryani's CP to clear dragged mobs"),
        (0, "", "Kill Doryani -> activate portal -> after cinematic loads town, Char Select to skip sleep!"),
    ]),
    (3, "G3_town", "Ziggurat Encampment", [
        (0, "", "Talk to Doryani -> Talk to Alva -> Enter Kingsmarch"),
    ]),

    # ===================== ACT 4 =====================
    (4, "G4_town", "Kingsmarch", [
        (0, "", "Rog Skip: Talk Doryani -> Alva -> press Esc TWICE for boat charter (talk Ange for trade)"),
        (0, "", "Fast Sail: Ctrl+Click Makoru | Early rare vendors: Arastas (jewelry/caster), Ngakanu (martial)"),
        (0, "", "Route: Kedge Bay FIRST (earliest +2 pts) -> Enter Kedge Bay"),
    ]),
    (4, "G4_8a", "Arastas (Vendor)", [
        (1, "", "Optional early rare jewelry / caster vendor (Servitor Marius) -> Respawn at CP to boat"),
        (0, "", "Sail -> Enter Ngakanu (Vendor) or Enter Kedge Bay"),
    ]),
    (4, "G4_11_1a", "Ngakanu (Vendor)", [
        (1, "", "Optional early rare martial weapons vendor (Ruhaki) -> Respawn at CP to boat"),
        (0, "", "Sail -> Enter Kedge Bay"),
    ]),
    (4, "G4_2_1", "Kedge Bay", [
        (1, "Exalted", "League: Exalted Orb | Tidal Cay [CP]: kill Noxious Ribs (Alch) + broken ship rare chest"),
        (1, "", "Map Piece in Stash [CP]"),
        (0, "", "Enter Journey's End"),
    ]),
    (4, "G4_2_2", "Journey's End", [
        (0, "", "Summon Tujen on entry! | Warning: Exploding boat near start kills you if you linger"),
        (0, "", "Kill Captain Hartlin (high phys) for Ingots | League: Alch -> [TP] Kingsmarch"),
    ]),
    (4, "G4_town", "Kingsmarch", [
        (0, "", "Talk to Dannig (Verisium Spikes) | Check vendors -> re-enter [TP] Journey's End"),
    ]),
    (4, "G4_2_2", "Journey's End", [
        (0, "", "Talk to Tujen & Freya -> Kill Omniphobia"),
        (0, "", "Sail to Abandoned Prison -> [TP] Kingsmarch (Tujen turn-in)"),
    ]),
    (4, "G4_town", "Kingsmarch", [
        (0, "+2 Weapon Pts", "Talk to Tujen (+2 Weapon Swap Pts + Skill Gem) -> Enter Abandoned Prison"),
    ]),
    (4, "G4_5_1", "Abandoned Prison", [
        (0, "", "Prison Gate Skip: Pounce/Leap across gate"),
        (0, "", "WARNING: Chapel Key (from Necromancers) DESPAWNS if you CP-reset or leave!"),
        (0, "+30% Flask Rec", "Open Chapel [CP] in one shot -> activate statue (+30% Flask Recovery) | League: Exalted"),
        (0, "", "Enter Solitary Confinement"),
    ]),
    (4, "G4_5_2", "Solitary Confinement", [
        (0, "", "Skip: Pounce/Leap barred gates at ~45-deg angle | Silver Charm ignores wave slow | Roll levers"),
        (0, "", "Kill The Prisoner (fire ballista at ~50% & ~25% HP to stop regen)"),
        (0, "", "Skip Hooded One -> click Return to Ship -> Enter Shrike Island"),
    ]),
    (4, "G4_7", "Shrike Island", [
        (0, "", "Ignore Sin | Save Damage Shrine CP -> CP back at boss"),
        (1, "Support Gem", "League: T4 Support Gem | Impaled corpse: Jade Club / Totemic Greatclub | Nest [CP]: Map"),
        (0, "", "Kill Scourge (stay behind him to dodge slam) -> Return to Ship -> Enter Isle of Kin"),
    ]),
    (4, "G4_1_1", "Isle of Kin", [
        (0, "", "Click Voltaxic Spire (MS + Light dmg PERSISTS through CP!)"),
        (1, "Support Gem", "Beast Pen [CP]: Nimbok (T4 Support) | Blind Beast [CP]: Greater Blank Rune (high light dmg)"),
        (1, "Jeweller's Orb", "Delve Site [CP]: Jeweller's Orb | Boat [CP]: Map Piece"),
        (0, "", "Enter Volcanic Warrens"),
    ]),
    (4, "G4_1_2", "Volcanic Warrens", [
        (1, "", "Magma Twins [CP]: kill Lightning 2nd = Topaz Ring; Fire 2nd = Ruby Ring"),
        (0, "", "Kill Krutog (phys+light) -> Return to Ship -> Enter Whakapanu Island"),
    ]),
    (4, "G4_3_1", "Whakapanu Island", [
        (1, "Support Gem", "Crabshell Cavern [CP]: T4 Support (ONE-SHOT ONLY: never respawns on death/CP!)"),
        (0, "", "Great White (walk to water to summon): Shark Fin | Pirate [CP]: Map Piece"),
        (0, "", "Enter Singing Caverns"),
    ]),
    (4, "G4_3_2", "Singing Caverns", [
        (1, "", "Beckoning Clam [CP]: Humming Pearl -> Rog in Kingsmarch (all-res Pearlescent Amulet)"),
        (0, "", "Kill Diamora -> MUST speak to Matiki after saving him -> Ship -> Enter Ngakanu"),
    ]),
    (4, "G4_11_1a", "Ngakanu", [
        (0, "", "Give Shark Fin to Kaimana (Kaom: +30% global def | Rakiata: Armour->Ele / Deflect / ES)"),
        (1, "", "Check Kaimana (rare jewelry) & Ruhaki (rare martial weapons) | Lv46 = Tujen gamble breakpoint"),
        (0, "", "Talk to Matiki on ship -> Enter Eye of Hinekora"),
    ]),
    (4, "G4_4_1", "Eye of Hinekora", [
        (0, "", "Peer into Well -> survive 3 Tests of Mettle"),
        (1, "Skill Gem", "Waterfall (between tests 2 & 3): Lv12 Skill Gem | League: Chaos Orb"),
        (0, "+Max Mana", "Silent Hall [CP]: press F (+Max Mana)"),
        (0, "", "Enter Halls of the Dead"),
    ]),
    (4, "G4_4_2", "Halls of the Dead", [
        (0, "", "Complete 3 Tattoo Trials (Dex/Light, Int/Cold, Str/Fire) | League: Exalted"),
        (0, "", "Kill Yama the White (Silver Coin) -> Enter Trial of the Ancestors"),
    ]),
    (4, "G4_4_3", "Trial of the Ancestors", [
        (0, "+2 Weapon Pts", "Talk Navali: Tattoo of Hinekora (+2 pts; also turns in forgotten blank tattoos)"),
        (0, "", "Return to Kingsmarch"),
    ]),
    (4, "G4_town", "Kingsmarch", [
        (0, "", "MUST talk to BOTH Hooded One AND Makoru before sailing! | Check vendors"),
        (0, "", "Sail -> Enter Arastas"),
    ]),
    (4, "G4_8b", "Arastas", [
        (0, "", "ANTI-SOFTLOCK: Must clear ENTIRE church pack before any CP-reset!"),
        (1, "Exalted", "Evening Bell [CP]: 3 Exalts | Regal Bell [CP]: 3 Regals"),
        (0, "Skill Gem", "Kill Torvian (bait rock throws into 3 casters to strip buffs; Lv12 Skill)"),
        (0, "", "Enter The Excavation"),
    ]),
    (4, "G4_10", "The Excavation", [
        (0, "", "Shrine Trick: When Countess talks, CP back to any shrine then return for Benedictus"),
        (0, "", "Kill Benedictus (immune at low HP; falling pillars = 1-shot) -> Pounce/Wolf through gate"),
        (0, "", "Pre-open [TP] -> leave Kingsmarch as soon as quest says 'Speak to Hooded One'"),
    ]),
    (4, "G4_town", "Kingsmarch", [
        (1, "", "Check vendors | Talk Rhodri (ship) -> Enter Ngakanu"),
    ]),
    (4, "G4_11_1b", "Ngakanu", [
        (0, "", "Disembark Skip: Spam Pounce getting off ship"),
        (0, "Jeweller's Orb", "League: Greater Jeweller's Orb (5L) | Optional: Abyssal Depths"),
        (0, "", "Enter Heart of the Tribe"),
    ]),
    (4, "G4_11_2", "Heart of the Tribe", [
        (1, "Spirit Gem", "League: Lv12 Uncut Spirit Gem (CPs = optional dead ends)"),
        (0, "", "Kill Tavakai (P1 stay melee; P2 dodge opening shotgun; hug arena edge for sun blast)"),
        (0, "", "Talk to Tavakai -> [TP] Kingsmarch (Acts 1-4 Complete!)"),
    ]),
]


def main() -> None:
    out_path = Path(__file__).resolve().parent.parent / "Plugins" / "ZonePathRadar" / "resources" / "leveling_guide_angormus.tsv"
    rows = []
    seen_ids = set()
    step_num = 0
    for act, area_ids, zone, steps in VISITS:
        assert 1 <= act <= 4, f"Invalid act {act}"
        assert area_ids.strip(), f"Empty area_ids for {zone}"
        for opt, reward, text in steps:
            step_num += 1
            sid = f"A{act}_{step_num}"
            assert sid not in seen_ids
            seen_ids.add(sid)
            assert "\t" not in text and "\n" not in text
            rows.append(f"{act}\t{area_ids}\t{zone}\t{sid}\t{opt}\t{reward}\t{text}")

    out_path.write_text("\n".join(rows) + "\n", encoding="utf-8")
    written = out_path.read_text(encoding="utf-8").splitlines()
    assert len(written) == len(rows) and len(written) > 180
    for line in written:
        assert len(line.split("\t")) == 7
    print(f"Wrote {len(rows)} steps across {len(VISITS)} zone visits -> {out_path}")


if __name__ == "__main__":
    main()
