# Changelog

## 2.0.3

**Changed**
- Moor of Fallen Skies: the route uses only as many explosives as it takes to catch the Runic Henges and then their Remnant. The rest stay with you instead of going to chests and monsters on the way; the Expedition window says how many are to spare.

## 2.0.2

**New**
- Liquid Verisium: the Expedition planner says which Remnants are worth a reroll. In the window and on both maps each one has a mark: green to keep, yellow for optional, red to reroll, and a lock once it was rerolled. The window lists the red ones, the best first, also those off the route that could become worth the way.
- A reroll inscribes a random reward at once, so the number beside it is a chance: how likely the result beats the best reward you can choose there now. It counts prices, your rune, golden rune and reward weights, the number of waves, the runes carried there already, the Remnants that come after it, and map modifiers that promise a number of rune slots. How often a reroll gives how many runes comes from 154 recorded rerolls; the rewards of one size are taken as equally likely, which the game does not tell.
- A Remnant that keeps its many rune slots ("7+ safe" or "7+ likely", or every Remnant on a map with at least 7 slots for all) is marked for a reroll whenever its best reward is below "Keep rewards from", and comes first in the list.
- "Expedition" > "Planner" > "Liquid Verisium" has the settings, kept with the profile: on or off, how eager, the price and the number of runes from which a reward is kept, and the most rerolls per Expedition.
- Hold the mouse over a rune in the Expedition window to see its name and what it does.
- The Expedition planner counts buried Verisium Sentries as a target. A Sentry gives the monsters around you runic modifiers from the moment it is unearthed, so it counts for more the earlier it goes off.

**Fixed**
- The number of explosives follows the game before the first one is placed. Extra ones that the map does not tell of were counted only after an explosive had been on the ground for a while, so the route started with too few.
- The gold border is right after a reroll: its place is read from the game again. When a combination has the same rune twice, only the one in the gold border gets it.
- A Remnant rerolled with Liquid Verisium shows the reward the reroll gave it, in the list and on the maps, instead of the one that would be suggested among those possible. Should it not be readable, the list says so. An earlier click on another reward no longer counts after a reroll.
- The suggested reward no longer points at another line for a moment when the rewards or their prices change.
- An explosive that was taken back while the next one was placed right after it, or from far away, no longer counts: not for the Runic Henges on the Moor of Fallen Skies, nor for the explosives left and the route.
- The ring for the next explosive stands on the ground where it is meant. On uneven ground it could show a spot beside it.

## 2.0.1

**New**
- Temple planner: when the Architect stands on the road, the plan first closes the paths over the top, from him to your other rooms, and only then says to kill him. That takes away the other tiles he could move to, so he lands on the purple tile more often. The dashed orange tiles show the paths that are missing and their shapes.

## 2.0.0

**New**
- Reward priorities for Verisium Remnants: "Expedition" > "Rewards" lists every reward a Remnant can offer, each with a number from 0 to 100. At a Remnant the reward with the highest number is suggested, whatever its price and runes, and the route goes to such Remnants. All start at 0, which changes nothing.
- The numbers belong to the Expedition profile. The page has a search, groups, prices and a list of the rewards you gave a number.
- The Expedition window shows your number in a gold mark beside the reward, in the headings and in the lists. A Remnant that offers such a reward is listed and marked on the maps even below the minimum price.

## 1.9.9

**Changed**
- Once the explosives of an Expedition have gone off, its chests lose their highlight on the map, the minimap and the ground, and leave the totals in the Expedition window. Chests of another detonator on the same map keep theirs.

**Fixed**
- Explosives that are still going off no longer count for the next detonator.

## 1.9.8

**New**
- Highlighted Expedition chests can be marked on the ground too: a ring where the chest is buried, gold when the route catches it and red when not, with a small picture of its type above. It is off at first: "Expedition" > "Display" > "In the game" > "Chest highlights on the ground".

**Good to know**
- On normal maps the game does not tell the type of a buried chest, so all of them count as "Other", which weighs 0 unless you change it.

## 1.9.7

**Changed**
- Temple planner: paths come first. Smithies and Golem Works are only suggested from the top corner on, once the paths are there.
- When the Architect stands where the paths have to go, the plan is to reach him and kill him once so that he moves away.
- Expedition chests: the maps no longer draw icons of their own over those already there. Only the types with "Highlight" get a ring, which stays one size: gold when the route catches the chest, red when not. "Show" is gone.

**Fixed**
- Working out the temple plan could hold up the game for up to 0.4 seconds, which could make PoeFixer switch the plugin off. It is faster now and runs beside the game, and the search for the temple window is spread over many frames.
- No more suggested paths that only join a path behind a room, and no long detours along the edge.

## 1.9.6

**New**
- Expedition chests by type: rare currency, currency, unique items, waystones, trinkets, gems, weapons, armour and other. "Expedition" > "Targets" has a weight for each, a switch for its icon and one to highlight it.
- The large map and the minimap show the icon of each chest, bright when the route catches it and dim when not. A highlighted type has a gold ring, red when the route misses it. The Expedition window counts the chests, as "2/3".
- Profiles for the Expedition weights, at the top of the "Expedition" tab: create, rename, delete and switch. "Default" starts with your weights of before and is always there; "Reset" puts the plugin's own weights back.

**Changed**
- Weapon chests weigh 40; armour, gem and other chests are left out until you give them a weight. The weight for currency chests stays as it was.
- "Use the weights of PoeFixer's own planner" puts them into a profile called "PoeFixer" and leaves yours alone.

**Fixed**
- The route no longer suggests a spot behind a wall that the game refuses: the length of the cable is measured around walls, as the game does.

**Good to know**
- A chest's type is read from its icon on the game's minimap. If one shows the wrong type, `config/expedition_log.txt` tells what was read, in the lines with "chest:".

## 1.9.5

**New**
- Atlas bookmarks also find maps by modifier, such as Grand Mirror, Corruption or Breach. The "Atlas" tab has a second list for them: type a part of the name, or pick from what your atlas has. It starts with "Grand Mirror".
- The atlas window shows two lists, "By name" and "By modifier". A map in the second one says why it is there, as "Razed Fields (Grand Mirror)".
- The x at the end of a row takes that map off the list for good. "Clear the list and start over" in the "Atlas" tab brings such maps back.
- Click the title of the atlas window to minimize it, and again to open it. The rings on the atlas stay.

**Good to know**
- The game's own data is read for this, and a game patch can move it. If maps are missing from "By modifier", `config/atlas_log.txt` tells what was read.

## 1.9.4

**New**
- Maps with "+1 Verisium Remnant with at least N Rune slots": the Expedition window and both maps mark the Remnant that comes from this modifier, so that you know which one to reroll. For N = 7: "7+ safe" (green) when only one Remnant fits, "7+ likely" (blue) for the best guess among several, "7+ ?" (amber) for the others. One that drops below 7 after a reroll loses its mark.

**Good to know**
- "Likely" is the Remnant with the lowest number in the map. That fitted all three maps it was checked on; the game does not say which one it is.
- On these maps the plugin notes the game's data of each Remnant in `config/remnant_log.txt` (12 MB at most), to check that rule. The file can be deleted.

## 1.9.3

**New**
- The Expedition route counts Oil Derricks and other objects that explode: what their own blast unearths is planned with. An explosive that reaches a derrick has an orange ring and a larger circle; the next one is back to the normal size.

**Changed**
- The Expedition window shows on maps only, no longer in towns or the hideout.
- Grand Expeditions: the plugin no longer looks for Breach, Delirium, Ritual, Abyss or the temple window there.

**Fixed**
- Lines to Breach, Delirium and other markers on the large map are no longer worked out anew every frame, which could make PoeFixer switch the plugin off for being slow.
- Ways to places that can't be reached, and reading the game's reward list, take far less time.

**Good to know**
- A part of the plugin that takes 20 ms or more is noted in `config/slow_log.txt`.

## 1.9.2

**Fixed**
- Also skip Pass C auto-detection (`IsLikelyPoiRoom`) in league-tileset zones so `BossEggs_*.arm` and `entrance_*.arm` no longer get lines/dots in Expedition Logbooks.

## 1.9.1

**Fixed**
- Expedition Logbooks (`ExpeditionLogBook_*`) no longer show junk `Boss`, `Entrance`, or scattered `Expedition` dots from prop rooms and `ExpeditionMarker` entities.
- League-tileset zones (Expedition Logbooks, Abyssal Depths, Breach Tower) skip global `*boss*` / `*entrance*` room rules.

## 1.9.0

**New**
- Atlas bookmarks: while the atlas is open, a list shows the maps you look for that you have not completed. Once seen, a map stays listed until you complete it, also when the atlas hides it. Each row shows how far away the map is, and maps on the screen get a numbered ring.
- Click a row to bring the mouse to the map. If it is off the screen, the plugin holds the left mouse button and drags the atlas until the map is in view. Moving the mouse, Esc or the right button stops it.
- An "Atlas" tab on the plugin's page: which maps to look for (type a part of the name, or pick from your atlas), dragging on or off, window size, and a button to forget all remembered maps. It starts with "Moor" and "Fallen Skies".

**Good to know**
- Bookmarks are kept for each character.

## 1.8.0

**New**
- A "Temple Plan" tab on the plugin's page: the temple you last saw at the console with its plan, and the finished layout to build towards.
- Every room shows its tier. Tiles that are still empty show the room and tier to reach, and passages between joined rooms are drawn.
- Rooms worth a medallion are marked: Quipolatl's to raise a tier, Juatalotli's to keep one from falling before a boss kill.

**Changed**
- Snake goals: the road and the line of Smithies and Golem Works on the edge come before the other rooms. The second sacrifice is kept for the snake's end at the Architect.
- The Architect's chance to land on his tile now follows D1REST's guide: the four rows nearest to Atziri, all eight tiles around empty, and half the time he stays. So it never goes above 50%, and the box says when a kill is worth a try.
- Spare rooms go where they help that chance most, and never behind a tile that has to fall. If a longer piece hangs behind such a tile, a way around it is shown first.
- Goal "Atziri kills": up to 6 spare rooms, beside the far end of the way instead of near the entrance. The last tile to the Architect or to the Royal Access Chamber can be any room.

**Fixed**
- Placements that closed a loop in the snake are no longer suggested.
- The road is laid again when the line on the edge needs it after it fell.

**Good to know**
- How the Architect moves and how many rooms fall come from guides: the game doesn't publish them.

## 1.7.0

**New**
- Temple planner: a goal "Atziri kills (atlas points)". It shows the shortest way to the Architect, a tile for the Royal Access Chamber he gives you, then the way to Atziri, and warns when a run would waste the chamber.
- It reads your temple points from the atlas tree (open its temple part once) and shows how many Atziri kills are left at 3 points each.
- An estimate of how many rooms fall when you close the temple, and when the Architect or Atziri is killed. The "reduced Temple Destabilisation" passives count.

**Changed**
- Snake goals: spare paths may fill the tiles the Architect could still move to, and the box says when killing him is worth a try.

**Fixed**
- A second Synthflesh Lab was suggested beside a Transcendent Barracks that already has one, and one beside a Garrison with an Armoury. The game doesn't allow either.

**Good to know**
- The numbers of rooms that fall are estimates from guides: the game doesn't publish them.

## 1.6.2

**Changed**
- With Remnants ticked, the Expedition route takes the shortest way to the ticked ones and ends at the last. It goes around the others unless that costs an extra explosive. Leftover explosives are no longer planned; "clear" goes back to the automatic route, which uses them.

**Fixed**
- With Remnants ticked, the route changed after an explosive was placed and led past Remnants that were not ticked. Now only an explosive placed off the route, or taken back, starts a new one.

## 1.6.1

**Fixed**
- Moor of Fallen Skies: the route could blow up the Remnant before the Runic Henges, so they added no rune slots. Every stop before the last henge now keeps well away from the Remnant.

## 1.6.0

**New**
- Choose the Remnants yourself: tick the box left of a Remnant in the Expedition window and the route goes only to the ticked ones. Leftover explosives take chests and monsters. The others are listed under "Skipped", and a pick your explosives can't reach says "out of reach". "clear", or finishing all your picks, goes back to the automatic route.

**Good to know**
- A skipped Remnant right beside the route can still be blown up.
- The new labels are in English only.

## 1.5.1

**Changed**
- "Min reward price" is set in the currency chosen under "Price currency" (Exalted for Auto). Switching the currency converts it, so the limit stays the same; a saved value carries over.
- "Name and weight of the gold runes" shows them on folded lists too, for the suggested or picked reward.

## 1.5.0

**New**
- Temple planner (own tab): in the Temple Console it shows where each room card goes, for one of two ready layouts or one from a simulator link. It marks rooms that can destabilize or be sacrificed, uses your medallions, and shows a way around a tile that holds the Architect's path.
- Moor of Fallen Skies: the Expedition route catches as many of the 8 Runic Henges as your explosives allow, then the Remnant they add rune slots to. The Expedition window counts them, for example "3 placed, 5 ahead = 8 of 8", and their rings are green.

**Good to know**
- The game only lists henges near you: walk the map before you place the first explosive.
- The henge route has been tested on simulated maps, not in the game yet. That the Remnant should come after the henges is our reading of how Expeditions work.
- The Architect's movement rules in the temple planner come from players, not from the game's own data.

## 1.4.0

**New**
- Switches for the route on the large map (Tab), its blast circles, and the next explosive on the minimap. With the circles off, the line, points and numbers stay.

**Changed**
- The Expedition settings are grouped: Display holds everything that is shown, by the place where it shows, and Route holds how the route is worked out. The rune list's own tab is gone; saved settings carry over.
- Explosives, placement distance and blast radius are set apart for normal maps and Grand Expeditions.

**Fixed**
- On normal maps the blast radius and placement distance were those of Grand Expeditions, so circles were too big and steps too long. They are now 28 and 90.
- Tablet bonuses to blast area and placement distance are counted.

**Good to know**
- The new values were measured in the game by the authors of ExpeditionIcons, not by us. If a circle does not match yours, adjust it under Expedition > Route.

## 1.3.0

**New**
- The Expedition window sorts Remnants into "Will detonate", "Next on the route", "Not on the route" and "Finished", with a burning bomb on those a placed explosive will set off.
- Each heading stands for the suggested reward, and for the one you picked once you click it in the game's list.
- Every rune of a combination is shown as an icon, with the total weight of its runes and the weight of the gold runes. The top of the window shows the rune weight of the whole planned route.
- Switches for what the lists show: reward name, prices, total weight, all runes, gold rune names (Expedition > Rune list).

**Changed**
- The route and the rewards are chosen together: early Remnants for the gold rune they pass on, late ones for what they give themselves.
- Every rune of a combination counts by its weight, and more runes count as more waves. Routes can lean more towards Remnants than before.
- A carried rune adds nothing at a Remnant that already has it.
- The total weight in the lists comes from this plugin's rune weights, no longer from PoeFixer's own.

**Fixed**
- The suggested reward was missing in some of the game's lists.
- The planner's log could record lines of other players' chat. Old lines stay in config\expedition_log.txt until you delete them.

**Good to know**
- Picking up your click in the game's list and the new reward choice have not been fully tested in game yet.

## 1.2.0

**New**
- One Expedition window with the route and every Remnant's possible rewards, in lists that fold.
- Suggested reward: marked in green in the game's own Runeshape Combinations list, with the reason beside it. If the first choice is not in the list, the best one that is listed is suggested.
- A pointer to the next explosive on both maps, and an explanation of the ring colors.
- The windows can be dragged by their title while playing. An Expedition window too tall for the screen scrolls with the mouse wheel anywhere on it.
- Choose the currency that prices are shown in, on the Planner tab too.
- A key to hold that hides the overlay, or shows it only while held (Tools tab, none set by default).

**Changed**
- The route stays still while you walk. It is worked out again after you place an explosive, or when settings change.
- Placed explosives stay counted however far you walk, and an undone one is taken off. The number left is read from the game where possible.
- "Prioritize expensive" weighs rewards by their price instead of giving all of them the same bonus.
- A Remnant rerolled with Liquid Verisium gets its new rewards.

**Good to know**
- The suggested reward, the hold key and the reroll handling have not been fully tested in game yet.

## 1.1.0

**New**
- Expedition explosive planner: draws a numbered route on the map from the explosive count, placement distance and blast radius. It takes golden runes early, and has weights for targets, runes and relic modifiers. "Biggest pack last" ends the route on the largest Remnant. It only draws the route and never places explosives.
- The planner can copy the weights of PoeFixer's own Expedition planner.
- Expedition rune list: reward icons and prices, numbered markers on both maps, and a hotkey to minimize it (F8 by default). Hover a row to find its marker.
- Azmeri wisp radar: icon, color and name for each wisp. The last seen position stays on the map.
- Strongboxes: shown on both maps and in a list, with the spirit inside.
- New settings page with tabs, switches and tables.

**Good to know**
- The planner, the rune list and the strongbox list have not been fully tested in game yet. All three are on by default and can be switched off in the settings.
- The planner starts from fixed values for explosive count, distance and radius, then adds the map's own bonuses. If they don't match your game, adjust them under Expedition > Planner.

## 1.0.6

- No longer switched off by the program as too slow, and no frame-rate drop with the large map open: the radar reads only the monsters, NPCs, chests and area transitions it draws instead of every object in the area (thousands on a map).
- Fewer walkable dots: at least 12 pixels apart, at most 20,000 per frame, thinned evenly when the map is zoomed out.

## 1.0.5

- Much faster with the large map open: the program no longer switches the plugin off as too slow on large areas.
- Walkable dots are drawn only where they are on screen and are thinned out when the map is zoomed far out.
- Map points now sit on the game's map at any terrain height.

## 1.0.4

- Built with the current plugin SDK: a controller that is not XInput reports no port (-1) even when ready.

## 1.0.3

- Follows the program language (ten languages).
- Chests, area transitions and Magic monsters are named as the game names them (Japanese, Traditional Chinese, Spanish and Russian).

## 1.0.2

- Works with the separate menu window (POEFixer 366): the host hands the plugin the right drawing context for its settings tab and for its overlay.
- The settings tab also sets its drawing context itself, so it draws in the right window with the menu in a separate window.

## 1.0.1

- Rebuilt with the updated plugin SDK headers (POEFixer 365 adds optional calls for UI control names, stash objects and tabs, wider entity scans and the host automation flag). No change in what the plugin does.

## 1.0.0

- First versioned release.
