# Changes

## 1.2 (2026-12-04)

The big one: **performance**. The game's own work per frame is about a third lower, the graphics
card does up to a third more, and the hitches are gone. Update from 1.1: unpack over your old
folder (your settings, names and the compiler stay); the launcher builds the game again once.

### Smoother

- **No more hitches when something new comes into view**: the graphics pipelines the game uses are
  made when it starts (a list comes with the game; each PC remembers the ones it needed), not in
  the middle of a match, where one could hold a frame up for a tenth of a second.
- **No more checks of the display while playing**: the refresh rate was measured again every 10
  seconds through a whole match, which could hold a frame up now and then (seen as a jerk in a fast
  camera pan). Now a few times after the start, and again when the window mode changes.

### Faster: the processor

- **Built for your processor**: on a PC with AVX2 and FMA (most since about 2013-2015, the Steam
  Deck too) the game is compiled for them, with the hardware's fused multiply-add for the
  PowerPC's own; a folder moved to another PC is built again for its processor.
- **Profile-guided optimisation**: the game comes with a profile of how it runs, measured in play,
  and the compiler lays out the busiest code by it (the same disc image always becomes the same
  code, so it fits every PC).
- The PowerPC's floating-point and paired-single operations are compiled into the game's code
  instead of being called, and its graphics commands go straight into the FIFO.
- Together: the game's work per frame 7.9 -> 5.4 ms on the test PC (Ryzen 5 5600X), and the frame
  rate it could reach 91 -> 128.

### Faster: the graphics card

- **Specialised shaders**: the GameCube's pixel pipeline (TEV) was drawn by one shader that works
  out each pixel's stages as it goes; now each combination the game uses gets a shader of its own,
  with everything it does not need left out. They are made before the game starts ("Preparing the
  graphics for this computer", with a bar): on the first start after installing that takes a while
  (on a Steam Deck about half a minute), later starts take them from the graphics driver's cache in
  seconds. So the game draws at its best from its first frame. On the test PC (RTX 3060): 6x 54 ->
  60 fps, 8x 29 -> 38 fps.
- **Fewer calls to the graphics driver**, which count most on the Steam Deck (there each goes
  through Proton's Vulkan layer): a change of pipeline keeps the textures and constants bound
  before it (a small change to SDL's Vulkan backend, see `THIRD-PARTY-NOTICES.md`), a draw binds
  only the textures it reads, and the scissor is set only when it changes. Readbacks of the
  picture (the game peeks at its depth) turn only the pixels read and keep their memory. The
  renderer's processor time a frame about a third lower (test PC: 3.2-3.5 -> 2.1-2.2 ms).
- **Smaller vertices**: draws with at most two texture coordinates (98% of them) hand the
  graphics card 48 bytes a vertex instead of 120, which leaves less to copy each frame and less
  memory traffic for the graphics card (on the Steam Deck it shares the memory with the
  processor). The renderer another tenth lower (test PC: 2.3 -> 2.0-2.2 ms a frame).

### Resolution "Auto"

- **The Recommended preset looks at your graphics card** and sets how far Auto may go (the
  launcher shows it: "This PC: ..."), from an RTX 4090 (6x) and an RTX 3060 (4x) to the Steam
  Deck (2x) and Intel's built-in graphics (1x).
- **Auto lowers the resolution when frames are missed** while the graphics card is behind (it
  waited for the card to be behind in a fifth of the frames, which a card a little too slow never
  was: the game then played in slow motion now and then), with supersampling too.

### Steam Deck

- **A preset of its own, "Steam Deck"**: on a Steam Deck (LCD or OLED, with Proton or Windows) the
  launcher and the menu offer it in Recommended's place: Recommended's game settings, Auto up to 2x
  (lowered to 1x if frames are missed), 4x anisotropic filtering, full screen as a borderless
  window. The Deck is recognised by Steam's `SteamDeck=1`, its board ("Jupiter", "Galileo") or its
  graphics' names (the OLED's "AMD Custom GPU 0932" was not known before, which made Auto go up to
  5x there).
- **Settings copied to another computer are adapted at each start**: the settings remember the
  computer they were made for. A folder copied from a PC to the Deck (or back, or from before 1.2
  to the Deck) gets that machine's preset, all of it: "Steam Deck detected: the Steam Deck preset
  is set." Another graphics card in a PC keeps your settings; Auto's limit becomes the card's, and
  a fixed resolution above it becomes Auto. The launcher says what it changed.
- **The game builds on the Deck itself**: Proton has no `curl.exe` and no `tar.exe`, so the
  compiler could not be downloaded there ("cannot download ... check the internet connection").
  Where Windows lacks them, the launcher now downloads (WinHTTP) and unpacks it (miniz) by itself.
- **A built game is not built again only because its disc image moved**: a folder copied to
  another computer remembered an image path that does not exist there, and the launcher offered
  to build the game anew. Now it takes the image in the `ISO` folder and goes straight to Play.
- Auto now lowers the resolution down to 1x (before: 2x at the least).
- Under Proton the display's refresh is not "measured" (Wine only estimates its retraces), and a
  Deck running at 90 Hz gets the advice to set it to 60 Hz.
- The graphics thread's short spin needs 6 cores of their own now (the Deck's 4 cores with 8
  threads share them with the game).
- **The game's code gets a core of its own** on processors with 3 or 4 cores of two threads each
  (the Deck): the graphics decoding and the renderer run on the other cores, not on the game's
  core's second thread, which slowed it down. On such processors the game also wakes the graphics
  thread far less often (a wake-up costs some 20 times as much under Proton as on Windows).
  `user\log.txt` says what was chosen ("cores:").
- The launcher's resolution list showed a broken character in "Auto (up to 2x here)".
- The launcher's build page is shorter: once your disc images are found it no longer shows their
  paths, so **Build the game** stays on the screen (on the Deck it was almost below its edge).

### Installing

- **A bar for the compiler's download and unpacking**: on Windows the launcher now downloads the
  compiler and unpacks it by itself (as on the Steam Deck), and the bar shows how far it is. With
  `tar.exe` the bar stayed empty while unpacking, which on a slow disk (a USB hard disk) took many
  minutes and looked as if the launcher hung. `curl.exe` is tried once if the download fails;
  `VS4E_SYSTEM_FETCH=1` uses `curl.exe` and `tar.exe` as before.
- **Less of the compiler is unpacked**: the tools for other targets, the debugger, clangd,
  clang-tidy and the Linux runtime libraries are left out (5135 files instead of 5836, 324 MB
  instead of 468 MB).

### Controllers

- **A controller becomes player 1 or 2 once it is used**: one that never sends anything (an empty
  virtual pad of a mapping program such as x360ce, DS4Windows or Steam Input) no longer takes player
  1's place, and a pad that Windows shows twice (as an XInput pad and again through DirectInput)
  is one player, not player 1 and player 2 at once. An Xbox pad was reported to work in the launcher
  but not in the game that way. With two controllers, the one connected first is still player 1.
- `user\log.txt` says which controller is which player ("... is controller 1: player 1"), with
  each controller's vendor and product.

### Virus scanners

- The game's library, built on your computer, now carries version information like the launcher
  (name, version, licence). Unsigned programs without any are what the guessing of some virus
  scanners likes to flag (Defender's "Wacatac.B!ml" was reported).

### Reports

- `user\log.txt` names the processor and graphics card, and has a line for every second of play
  in which frames were missed, with what held them up (processor, graphics card, waiting) and how
  much processor time the game, the graphics decoding and the renderer took a frame: please add it
  when you report stutters or slow motion.
- `VS4E_PROFILE=START,SECONDS` (an environment variable, on the Steam Deck a launch option:
  `VS4E_PROFILE=60,30 %command%`) samples where the processor's time goes, from START seconds on
  for SECONDS seconds, into `user\log.txt` and `user\profile_raw.txt`. A file `user\profile.txt`
  with `START,SECONDS` does the same without a launch option. While it holds a thread it no longer
  takes memory or reads outside that thread's stack (under Proton the game crashed as sampling
  began).

## 1.1 (2026-11-23)

The big ones: a **main menu with a league** for 2 to 8 teams, **15 more countries**, **save
states**, and the announcer calling the new teams by name. Update from 1.0: unpack over your old
folder (your settings, names and the compiler stay); the launcher builds the game again once.

### Main menu and league

- **Main menu**, the game's own (hidden in the arcade version): after Start on the title it offers
  **ARCADE CUP**, **LEAGUE** and **QUIT** (ends the program). The floodlit stadium of the match-up
  screen behind it, dark panels behind the text, headings in yellow. Its music goes on into the
  league and the Arcade Cup until the match begins.
- **League**, the game's own "Ghost League", put in English: 2 to 8 teams, each played by a player
  or the COM (with its level 0 to 4), from all teams of the game and the 15 new ones. Its country
  grid lists every country (up to 12 a region). The ghost recording step (it needs the arcade's
  card) is left out. Headings LEAGUE, TEAM SELECT and TABLE.
- **The table**: rank, who plays each team (**C** the COM, **P1**, **P2** ... the players), the
  team, the results against each team (the columns headed by the teams' codes: BEL, GHA ...), goals
  scored (GF), goal difference and points; ordered by points, goal difference, goals scored, then
  the matches among the teams still level.
- **Before each match**: a pass plays it (COM against COM: watches it), a **shot simulates it**
  (the game's own simulation, as for the tournament's qualifying groups), also a match you play.
  While a COM match is watched, Start leaves it: the score so far stays, the time left is simulated
  on top. With time limits off the table waits until you press (it went on by itself after 15 s);
  as it comes it takes no button for a moment, so a press at the end of a match does not start the
  next one.
- **Controls**: a match is played with the controls that went on from the table: your gamepad or
  keys also when your team plays away (the game read the away side from player 2's).
- **Matches**: a league match ends with its highlights and the winner's celebration ("WINNER",
  whoever won; the announcer's "Winner!"; the versus music), no "QUALIFIED", no "YOU LOSE", no
  "CONTINUE?" after a draw (it could end the league): back to the table. A team the COM plays is
  marked "COM" (was "P1"/"P2"). Replays, the celebration and the highlights can be skipped by any
  player (after a goal of the COM nobody could). The losing side no longer cheers at the whistle.
- **Button hints** (the panels with the buttons, the goalkeeper's at a free kick, the seconds to
  choose) only for a side a person plays, not the COM's.
- **League end**: the champion's row in yellow, "CHAMPION: ..." below the table (shared titles, or
  "DRAW - no champion." when all are level), the announcer's "Winner!" and **the champion's name**.
  A pass starts a new league, a shot goes to the main menu.
- With your own *Virtua Striker 2002* image beside the game's (see below), the league's screens
  have that game's league background; else the stadium.

### 15 more countries

- **Austria, Bolivia, Egypt, Honduras, Hungary, Kuwait, Liberia, Morocco, Peru, Qatar, Tahiti,
  Thailand, Tonga, United Arab Emirates and Wales**: their kits, numbers and fans' banners are on
  the game's disc but they were never teams. Each now has a squad of about 2006 (from the 2004
  Asian Cup, 2006 Africa Cup of Nations, 2004 OFC Nations Cup, 2004 Copa America and 2005 Gold Cup
  squads and national-football-teams.com), with their tournament shirt numbers (the rest guessed
  by position), names written like the names file ("R. Giggs"), its own select panel, the official
  flag (Wikimedia Commons, in the game's style) and its own kit icons.
- They play in the Arcade Cup's qualifying groups of their confederation and in the league.
- The statistics board shows their codes (WAL, QAT ...) in the board's letters (was Latvia's "LVA").
- Team select tabs of more than 10 teams scroll; the list's flags and kit icons follow.
- Against a team in the same colours a new team changes to its away kit (Thailand and Bahrain both
  played in red).
- The stadium has the waving flag and both fans' banners of Bolivia, Thailand, Tahiti and Liberia
  (the disc lacked them: whatever was loaded before showed), and their flag on the second side's
  scoreboard and panel no longer shows Korea's through it.
- **The announcer** calls Austria and Egypt (his own calls, unused on the disc), Hungary, Kuwait and
  Wales (made of his own words: Hungary is "Hong" of Hong Kong, "-gari" of Bulgaria and the "-ee"
  of Italy). The other 10 with your Virtua Striker 2002 image, 9 of them in his own voice with the
  2005 image (see below).

### Save states

- While paused (Back/Share/View or P), **Y / Triangle saves the game's state**, anywhere: menus,
  league table, team select, a match. The pause card shows the button; "State saved" confirms it,
  then the game asks **Quit the game?** (Y: yes, any other button: back to the game).
- At the next start: **Resume save state?** Y goes on exactly there (the league with its table,
  the match with its score and time, your controls); any other button starts as usual and deletes
  the state. One save state (`user/savestate.bin`, about 56 MB); a new one replaces it.

### Game

- **COM strength** (Game page): *Auto* (the game's own, by difficulty and round) or a fixed level 0
  to 4 for the Arcade Cup's COM. The presets set it to Auto.
- Any button skips the opening logos and the advertising film (about 90 s after each start) and,
  once the announcer has called the game's name, starts a game on the title.
- Replays no longer show the tactics panels and the name of the player on the ball, nor does the
  celebration after a goal (the scoreboard stays).
- Names on shirts: the "shirt" of `names_edited.toml` goes on the back ("ZE ROBERTO", was
  "ROBERTO"); without one, the game's own names keep a surname in capitals whole ("DE ROSSI", "VAN
  BUYTEN"). Shirts with thin stripes (Ireland, Uruguay, Paraguay) show the name in the shirt's own
  lettering colour (Ireland's green shirt had it green on green).

### Your other discs (optional)

- **Virtua Striker 2002** (GameCube, USA; `.iso`, `.gcm` or `.ciso`) in the same folder as the
  game's image: the announcer calls Bolivia, Honduras, Liberia, Morocco, Peru, Qatar, Tahiti,
  Thailand, Tonga and the United Arab Emirates (taken from it at each start), and the league's
  screens get its league background.
- **Virtua Striker 4 of 2005** (Export, Rev A; a decrypted GameCube-format image, `.iso`, `.gcm` or
  `.bin`) in the same folder: the announcer's own calls of Honduras, Hungary, Kuwait, Morocco, Peru,
  Qatar, Tonga, the United Arab Emirates and Wales, the original select panels, list flags and kit
  icons of 11 added countries, and **Music of 2005** (Sound page: its title and team select music;
  the presets leave it off).
- Without them everything plays just the same; only these calls, pictures and the music are missing.
- **The launcher shows which discs it found**: once your image is found, the Play page lists the
  required disc and both optional ones (found or not, with their paths) and says what a build now
  gives with them. It looks again every few seconds, so a disc put in the folder shows at once.
  The same on the command line: `vs4-2006-enhanced.exe --discs IMAGE`.
- An image with the game's ID but another executable (such as the 2005 release) is never taken for
  the game.

### Fixes

- Quitting no longer crashes now and then while the game closes (unseen: only a `crash-report.txt`
  was left in `user/`).
- A league match of the COM against the COM that you watch no longer stops at half time when
  *Time limits* are off: such a match keeps the game's own timers, so the second half starts by
  itself (nobody would press a button there).

## 1.0 (2026-11-19)

The first version: *Virtua Striker 4 Ver.2006* (Export, `GVSJ8P`) on Windows, built from your own
disc image.

- One program: a launcher window that checks your image, builds the game (downloading the
  compiler once) and starts it; **Start directly** skips the window.
- Presets **Recommended** (full screen) and **Original**; every setting also in the game's menu (Esc).
- Automatic resolution that follows the graphics card: one step lower when it does not keep up.
- Picture: widescreen, up to 8× the cabinet's resolution (automatic: up to 4×), supersampling,
  anisotropic filtering, borderless or full screen, even frame pacing with G-SYNC/FreeSync, 120 Hz
  on 144 Hz displays without them.
- Game: free play, choosing screens and set pieces without time limits, longer matches (1.5×, 2×, 3×), time of
  day, the match ball, a wider camera, smaller player markers, the long goal replay, the ball
  trail and the button hints on or off, the players' names on their shirts.
- The players' names: the squads around 2006 come with it (`names_wm2006.toml`, copied to
  `user/names_edited.toml` the first time, yours from then on), with a check.
- Controls for keyboard and gamepads, two players; pause; the cabinet's test menu.
- Portable: everything stays in the folder.
- Update check: the launcher tells you when a newer version is on GitHub (Info page: on/off).

Known limits: see the end of [docs/guide.md](docs/guide.md).
