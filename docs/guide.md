# Guide

## The launcher

- **Play**: the first time, choose your disc image and build the game. Before you build, the page
  shows your discs: the required one and the two optional ones (Virtua Striker 2002, Virtua Striker
  4 of 2005), found or not, and what the game will have with them. Then pick a preset and press
  **Play**: the window closes and the game starts, in the same program (`vs4-2006-enhanced.exe` is
  the only one you see, in the task manager too). When you quit the game, the program ends.
- **Start directly** (on the Play page): from the next start on, the game starts at once, without
  the launcher's window. Hold **Shift** while it starts to get the window anyway.
- **Game, Video, Sound, Controls**: the same settings as the game's own menu (Esc in the game); both
  change the same files, `settings_vs4.toml` and `controls_vs4.toml` in the `user` folder.
- **Names**: the players' names (`names_edited.toml`; the squads around 2006 come with it), with a check.
- **Info**: versions (with the commit each was built from), licences, and **Check for updates**
  (on by default; see [Updating](#updating)).

Mouse, keyboard and gamepad all work: the stick or d-pad moves, A (Cross) chooses, LB/RB (PgUp/PgDn)
change the page.

If the game must be built again (after an update of the package, for one), the Play page says so
and why, with a **Build the game** button.

## Presets

The **Steam Deck** preset (on a Steam Deck in Recommended's place) is Recommended, but for the
display (full screen as a borderless window), the resolution (automatic, at most 2×) and
anisotropic filtering (4×); see [Steam Deck](#steam-deck).

| | Recommended | Original |
|---|---|---|
| Aspect ratio | the window's (widescreen) | 4:3 |
| Display | full screen (exclusive) | as you had it |
| Resolution | automatic, at most 4× (lower when the graphics card does not keep up) | 1× (the cabinet's) |
| Anisotropic filtering | 16× | off |
| Free play | on | off (coins) |
| Time limits | off: choosing screens and your set pieces wait | as at the cabinet |
| Match length | 2× | as set in the test menu |
| Players' names | the names file (the squads around 2006, or yours) | the game's |
| Camera distance | 1.75 | 1.00 (the game's) |
| Player markers size (100, 75, 50 or 25%) | 50% | 100% |
| Goal replay | Best | Original |
| Ball trail in replays | On | On |
| Button hints | Off | On |
| Names on shirts | On | Off |
| COM strength | Auto | Auto |
| Music of 2005 (with Rev A only) | Off | Off |
| Time of day | Clock | Clock |
| Ball | the game's | the game's |

**Camera distance** (1.00 to 2.00) shows more of the pitch: the match's side camera stays where
the game puts it and its view widens. Set pieces and replays keep the game's view.

**Ball trail in replays**: the game draws the ball's coloured trail in the replay of the day's best
goal; *Off* leaves it out (and its sound), the replay stays the same.

**Button hints**: at a set piece, or with your goalkeeper holding the ball, the game shows which
button does what. *Off* leaves that panel out; the seconds left to choose still count down, and the
buttons work as before.

**Names on shirts**: each player's last name on his back in place of the country, in that shirt's
own lettering (its letters, colour and outline), above his number; the names come from the
players' names in use (with **Players' names** on: yours). The lettering is cut out of the
countries' names on all the shirts when the game starts, which takes a moment: the first match
may show the countries until then. Very long names are drawn narrower. On a few shirts with
stripes right behind the name the cloth around a short name looks a little smoothed.

**COM strength**: how well the COM plays in the Arcade Cup. *Auto* is the game's own: by the test
menu's difficulty and the round, stronger from round to round. *0* (weakest) to *4* sets that level
for every match, as the league lets you choose for each of its COMs. From the next match.

**Time of day**: *Clock* is the game's own choice, by this computer's clock (day, evening or night);
*Day*, *Evening* or *Night* sets it for every match, from the next one.

Changing one of these makes the preset **Custom**.

## Other settings

**Video**

- **Window mode**: *Borderless* is a window over the whole display, at the desktop's refresh rate;
  *Fullscreen* gives the display to the game, at a refresh rate of its own. Both look the same; try
  *Fullscreen* if Alt+Tab or overlays get in the way of a smooth picture. F11 or Alt+Enter switches
  between full screen and a window.
- **Aspect ratio**: *Auto* follows the window's shape (widescreen on a widescreen display); *4:3* is
  the cabinet's picture.
- **Resolution**: how sharply the game draws, as a multiple of the cabinet's 640×528. *Auto* takes
  the window's size (3× on a 1440p display, 4× on 4K), at most 4×. It watches the graphics card
  while you play: when the card falls behind for 20 seconds, Auto goes one step lower (not below
  2×), says so, and keeps that limit for the next starts ("Auto (up to 3× here)"; `auto_resolution_limit`
  in the settings file, 0 to measure again). If the game stutters, lower it yourself first.
- **Anti-aliasing**: *Supersampling* draws at twice the automatic resolution and averages it down
  (smoother edges, much more work for the graphics card).
- **Anisotropic filtering**: sharper textures seen at an angle (the pitch, the boards); costs
  almost nothing.
- **Frame pacing**: shows each frame on the game's own 60 Hz tick, as the cabinet's display did.
  Smoother with G-SYNC or FreeSync, about half a frame later. *Auto* (the default) turns it on when
  the display is found to refresh at a variable rate.
- **Match the refresh rate**: the game runs at 60 frames a second. On a display without G-SYNC or
  FreeSync whose rate is no multiple of 60 Hz (144 Hz, 165 Hz), the display runs at 120 or 60 Hz
  while the game does, for even motion, and goes back when the game ends.

**Sound**: the volume.

**Game**: besides the presets' settings, **Free play** (no coins) and the pauses: **Pause while
the menu is open** and **Pause when unfocused** (when another window is in front).

What the cabinet's operator sets (the difficulty, the match's **TIME SET**, Event Mode) is in
the game's own **test menu** (F2, or *Test menu* in the menu): see below.

## League

After Start on the title the main menu offers **ARCADE CUP**, **LEAGUE** and **QUIT** (ends the program). A league
has 2 to 8 teams; for each you choose PLAYER or COM (with the COM's level) and a country. The
table shows who plays each team (**C** the COM, **P1**, **P2**, ... the players), every team's goals
scored (GF), goal difference and points, and the results against each team (headed by its code); a pass goes on to the next
match, a shot simulates it (see below). With time limits off the table waits for you. Teams are ordered by points, then goal difference, then goals scored, then the matches
among the teams still level.
With Virtua Striker 2002 in the ISO folder the league's screens have that game's league background.

Before each match the table offers a choice: **pass** plays it (or, the COM against the COM,
watches it), **shot** simulates it (the game's own simulation, as for the tournament's qualifying
groups) and the result is in the table at once. While you watch such a match, **Start** leaves it: the score so
far stays, and only the time still to play is simulated on top of it, so a team can only add goals. A watched match runs
by itself with the game's own timers (the half time too), also with time limits off.

The match is played with the controls that went on from the table (a pass with player 1's
gamepad or keys: player 1's, also when your team plays away). With two players in one match each
keeps their own. As the table comes it takes no button for a moment, so that a press at the end of
a match does not start the next one.

Over a team the COM plays the marker says **COM**, as in the Arcade Cup. The celebration shows
**WINNER**, whoever won. A draw ends the match and goes back to the table. Replays, the winner's
celebration and the highlights after the final whistle can be skipped (pass or shot) by any
player, also after a goal of the COM.

When all matches are played the champion's row is yellow and the line below names it
(**CHAMPION: ...**, or **CHAMPIONS: ...** when the first are level on everything, or **DRAW - no
champion.** when all are); teams level on everything share their place. The announcer says
"Winner!" and the champion's name. A **pass** starts a new
league, a **shot** goes back to the main menu.

## Controls (defaults)

| | Player 1 | Player 2 |
|---|---|---|
| Lever | arrow keys | I J K L |
| Start | Enter or 1 | 2 |
| Short pass | Z | B |
| Long pass | X | N |
| Shoot | Space | M |
| Dash | Left Shift | Right Shift |
| Tactics up / middle / down | Q / E / R | 7 / 8 / 9 |
| Coin | 5 or C | |

Gamepad (of the controllers in use, the one connected first is player 1, the next player 2): left stick = lever, A/Cross short pass,
X/Square long pass, B/Circle shoot, Y/Triangle or RB dash, d-pad left / up / right
tactics up / middle / down, Start/Options start.

This program's own: **Esc** (or the PS/Guide button, or Back+Start together) opens the menu; **P** or
**Back/Share/View** pauses; the coin on a gamepad is a click on the touchpad (PlayStation) or the Share/Capture
button (Xbox Series, Switch). Each coin makes the game's coin sound, a short click.
F11 or Alt+Enter: full screen. F12: screenshot. F2: the cabinet's test menu.

**Save state**: while paused, **Y** (gamepad Y/Triangle, or the Y key) saves the game's state,
wherever you are (menus, league table, a match). "State saved" confirms it, and the game asks
**Quit the game?**: Y quits, any other button goes back to the game. When the game starts next,
it asks **Resume save state?**: Y resumes it, any other button starts the game as usual and
deletes the save state. There is one save state; a new one replaces it.

**The test menu** goes by the cabinet's buttons: **Service** (F1) moves to the next item, **Test** (F2)
chooses it. While it is open, the lever up and down (arrows, stick) move up and down, and a short pass
or Start (Enter) chooses.

## Your players' names

`names_edited.toml` in the `user` folder holds the names for the game's players, by team and
place. The first start puts the names that come with the program there (`names_wm2006.toml`:
the squads around the 2006 World Cup; lines marked `# check` are not verified). It is your copy
from then on: change it as you like, an update does not replace it. Delete it to get the 2006
names back; `names_edited.example.toml` says how to write the file;
**Check the file** lists names the game cannot show (more than 19 characters, letters it has no
glyph for), players given twice and players left out. The game uses the file with "Players'
names: Edited data" (Recommended), from the next team selection. On the command line,
`vs4-2006-enhanced.exe --check-names user\names_edited.toml` does the same check.

## The command line

`vs4-2006-enhanced.exe --help` lists everything. In short:

| | |
|---|---|
| `--launcher` | the window, even with Start directly on |
| `--play` | the game at once (it must be built) |
| `--build [IMAGE]` | builds the game from the image (else the one it was built from, or one in `ISO`); `--force` builds it again |
| `--check-names FILE` | checks a names file |
| `--check-update` | asks GitHub whether there is a newer version |
| `--discs IMAGE` | the optional discs found beside the image, which the game uses |
| `--data-dir PATH` | another folder for settings, controls, saves and logs |
| `--window-mode borderless\|fullscreen`, `--fullscreen`, `--windowed` | how the game shows |
| `--resolution auto\|1-8` | how sharply the game draws |
| `--preset recommended\|original` | that preset's settings |
| `--set KEY=VALUE` | any setting of `user\settings_vs4.toml`, e.g. `--set button_hints=off` |

The game's options are for that start only (with `--play`, or for the Play button); the settings
file keeps its own. The game's messages go to `user\log.txt`, a crash report to
`user\crash-report.txt`.

## Steam Deck

The package for Windows runs on a Steam Deck through Proton (tested on a Steam Deck LCD with Proton
Experimental). The launcher recognises the Deck and chooses the **Steam Deck** preset by itself:
Recommended's game settings, Auto up to 2x (it goes down to 1x when frames are missed), 4x
anisotropic filtering, full screen as a borderless window. Night matches run at a steady 60 fps
there, with a rare short drop when the floodlit pitch fills the screen.

### Setting it up on the Deck

1. Switch to the **Desktop Mode** (Steam button > Power > Switch to Desktop).
2. Download the package (`.zip`) from the Releases page and unpack it into a folder of its own,
   for example `/home/deck/Games/VS4-2006-Enhanced`.
3. Copy your disc image into that folder's `ISO` folder, the optional ones (Virtua Striker 2002,
   Virtua Striker 4 of 2005) next to it. The launcher finds them there by itself.
4. Open Steam: **Games > Add a Non-Steam Game to My Library > Browse**, set the file type to
   *All Files*, choose `vs4-2006-enhanced.exe` and press **Add Selected Programs**.
5. In the library, the game's **Properties > Compatibility**: tick *Force the use of a specific
   Steam Play compatibility tool* and choose **Proton Experimental** (or a current Proton).
6. Start it. The first time, the launcher downloads the compiler (about 190 MB, so it needs the
   internet once) and builds the game: this takes some minutes on the Deck. Its first start then
   prepares the graphics (about half a minute); later starts are quick.
7. Check that the preset says **Steam Deck**, and press **Play**. With **Start directly** on, the
   next start goes straight into the game; to see the launcher again, write `--launcher` in the
   game's **Properties > Launch Options** (and remove it afterwards).
8. Back in the **Gaming Mode**, the game is in your library under *Non-Steam*.

In the launcher, the stick or d-pad moves, A chooses and L1/R1 change the page.

### Or built on a PC and copied

If the game is already built on your Windows PC, you can copy the whole folder to the Deck (USB
stick, network) with the disc image in its `ISO` folder, and go on with step 4. The game is not
built again if your PC's processor has AVX2 and FMA, as the Deck's has (most PCs of the last
ten years); otherwise the launcher says so and builds it on the Deck. At its first start on the Deck
the settings are set to the **Steam Deck** preset (a PC's settings would be too much for it): the
time of day, the match length and so on must be chosen again there. Your controls, names, save
state and the cabinet's records stay. `user/gpu-cache` (an NVIDIA card's shader cache) is not used
on the Deck and can be deleted.

### Good to know

- **Controls**: the Deck's own buttons are a gamepad (see [Controls](#controls-defaults)): the left
  stick is the lever, A short pass, X long pass, B shoot, Y or R1 dash. The Steam button
  belongs to Steam: open the game's menu with **View + Menu** together (Back+Start).
- **Refresh rate**: keep the Deck at 60 Hz (Quick Access > Performance) without a frame limit
  below 60 and without a lowered TDP. An OLED Deck at 90 Hz gets the advice to set 60 Hz.
- **Steam's performance overlay** (Quick Access > Performance) shows the frame rate; the game's
  own report of missed frames is in `user/log.txt` (lines `[perf]`).

## Your files

Everything of yours is in the `user` folder:

| | |
|---|---|
| `settings_vs4.toml` | the settings (the menu's and the launcher's) |
| `controls_vs4.toml` | the controls |
| `names_edited.toml` | your players' names |
| `launcher.toml`, `images.toml` | Start directly and Check for updates; the disc image the game was built from |
| `*.bin` | the cabinet's memory: the test menu's settings, the game's records |
| `savestate.bin` | the save state (about 56 MB) |
| `log.txt`, `crash-report.txt` | what the last start wrote; a crash's report |
| `gpu-cache` | the graphics driver's shader cache (rebuilt when deleted) |

To back up, copy the `user` folder. To go back to the defaults, delete `settings_vs4.toml` (the
settings) or `controls_vs4.toml` (the controls) while the game is not running; the cabinet's memory
is reset in the test menu, or by deleting the `*.bin` files.

## Updating

When the launcher's window opens, it asks GitHub whether there is a newer version (only that:
the version's number is fetched, nothing is downloaded and nothing about you or your game is
sent). If there is, the Play page says so, with a button to the new version's page. Turn it off
with **Check for updates** on the Info page (or `check_updates = false` in `user\launcher.toml`);
**Check now** there asks again. With Start directly on, the window does not open, so there is no
check either.

Unpack the new package over the old folder (or into a new folder and copy your `user` folder
into it). If the new version needs the game built again, the Play page says so and builds it from
the same disc image, with one button.

## If something goes wrong

- **"needs a graphics card whose driver has Vulkan"**: install the current driver from your
  graphics card's maker (NVIDIA, AMD, Intel); the one Windows Update brings sometimes lacks Vulkan.
- **The image is not accepted**: it must be *Virtua Striker 4 Ver.2006*, the Export release
  (`GVSJ8P`), as `.iso` or `.gcm`; a compressed image (`.rvz` and others) must be converted to
  `.iso` with Dolphin first (see `ISO\README.txt`).
- **The build fails**: the Play page shows why. The first build downloads the compiler (about
  190 MB), so it needs the internet once; a virus scanner may hold up or block the compiler in
  `toolchain\`. `vs4-2006-enhanced.exe --build` in a console shows every step.
- **"already running from this folder"**: the game is still running (maybe hidden behind another
  window, or ending); close it, or end it in the task manager.
- **It stutters**: **Window mode: Fullscreen** (Recommended has it) is the smoothest; then lower
  **Resolution**, turn **Anti-aliasing** off, and close programs that use the graphics card. With a 144 Hz display and without G-SYNC or FreeSync, keep **Match the
  refresh rate** on.
- **"Your display supports a variable refresh rate, but it is off"**: information, not an error.
  Turning on G-SYNC or FreeSync in the graphics driver gives the smoothest picture; the game runs
  without it.
- **It crashed**: `user\crash-report.txt` and `user\log.txt` say what happened; please add both
  when you report a problem.

## Known limits

- Windows, or a Steam Deck through Proton (no Linux build of its own).
- No IC cards (the card readers are switched off) and no play between two cabinets.
- High resolutions need a strong graphics card (see the README).
- The players' names on the shirts' backs are planned for after version 1.
