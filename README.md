# AntiGatekeep (POEFixer SDK v6 Plugin)

Draws full-map A* pathing lines to zone exits, rooms (`.arm`), and tile targets (`.tgt`) immediately after loading into an area.

## Build via GitHub Actions (no local Visual Studio required)

1. Push this repo to GitHub (`AntiGatekeep`).
2. Open the **Actions** tab → **Build AntiGatekeep** → download `AntiGatekeep-x64-Release`.
3. Extract `AntiGatekeep.zip` into your POEFixer folder so the DLL sits at:
   `Plugins/AntiGatekeep/AntiGatekeep.dll`
4. Restart POEFixer and enable **AntiGatekeep** under **Plugins**.

## Customizing exit rules (`config/targets.json`)

- On first run, the plugin creates `Plugins/AntiGatekeep/config/targets.json` with default wildcard rules (`*Exit*`, `*Boss*`, `*Arena*`, `*Waypoint*`, `*transition*`).
- Stand near any zone exit and click **Dump Zone Rooms & TGTs** in the plugin's settings tab.
- Open `Plugins/AntiGatekeep/config/zone_dump.txt` (nearest rooms & TGTs are listed first), add the matching rule to `config/targets.json`, and click **Reload targets.json**.
