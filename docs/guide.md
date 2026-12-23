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
| Resolution | automatic, as far as your graphics card goes (lower when it does not keep up) | 1× (the cabinet's) |
| Anisotropic filtering | 16× | off |
| Free play | on | off (coins) |
| Time limits | off: choosing screens and your set pieces wait | as at the cabinet |
| Match length | 2× | as set in the test menu |
| Match clock | Football (0 to 90 minutes) | Original (a half's time left) |
| Substitutions | Original (3 a match) | Original (3 a match) |
| Line-up before the match | Auto | With Start |
| Squads | Complete (the whole squad) | Original (16) |
| Offside | On | On |
| Gameplay | Enhanced | Original |
| Player switch | Semi-auto | Original (full auto) |
| Pass ahead | On | Off |
| Extra buttons (switch player, through pass, keeper out) | On | Off |
| Draws | Golden goal + penalties | as set in the test menu (a draw) |
| Stadium | Original | Original |
| Players' names | the names file (the squads around 2006, or yours) | the game's |
| Camera distance | 1.75 | 1.00 (the game's) |
| Player markers size (100, 75, 50 or 25%) | 50% | 100% |
| Goal replay | Best | Original |
| Ball trail in replays | On | On |
| Button hints | Off | On |
| Names on shirts | On | Off |
| COM strength | Auto | Auto |
| COM goalkeeper | Original | Original |
| Music (2005 with Rev A, 2002 with Virtua Striker 2002) | 2006 | 2006 |
| Half-time music (with Virtua Striker 2002) | Original | Original |
| Ad boards (2005 with Rev A) | 2006 | 2006 |
| Time of day | Clock | Clock |
| Ball | the game's | the game's |

**Music** (Sound page): **2006** is the game's own. **2005** (with the Rev A image beside the game's)
plays that release's title and team select music. **2002** (with Virtua Striker 2002 beside the
game's image) plays that game's music in the team select and main menu, the highlights after a
match, after a won and a lost match and in the attract; the title (with the announcer's call) and
the cup's own pieces stay. From the next start.

**Half-time music** (Sound page, with Virtua Striker 2002 beside the game's image): **2002 (by
score)** plays Virtua Striker 2002's half-time music for your score: one of its two pieces when you
lead, one of its two when you are behind, any of the four when level (drawn anew for each half
time). **Original** is the game's own. It does not depend on *Music*. From the next start.

**Ad boards** (Game page): the advertising boards round the pitch. **2006** is the game's own.
**2005** (with the Rev A image beside the game's) shows that release's boards, **2002** Virtua
Striker 2002's (the game's disc has them too, so no other image is needed), **SEGA** SEGA's alone
and **Sonic** Sonic Team's, Sonic's and Phantasy Star Online's. From the next start.

**Camera distance** (1.00 to 2.00) shows more of the pitch: the match's side camera stays where
the game puts it and its view widens. Set pieces and replays keep the game's view.

**Player names**, **Tactics**, **Radar**, **Scoreboard**: the match display's parts, each on or off
(at once, also from a match's Settings): the names of the players on the ball along the foot
(with their positions), each side's tactics and formations, the little pitch with all the
players, and the score and clock at the top. **Player markers**: P1, P2 and COM over the players
with the bar beside them (and the arrows at the picture's edge); **Power gauge**: the bar over a
player's name while a pass's, a cross's or a shot's button is held (L.PASS, SHOOT, ...). Replays
keep their own display.

**Replay videos**: while a replay plays - a goal's, a chance's, the highlights after the final
whistle, or the instant replay - **D-pad down** (on the keyboard the cursor key down) saves it as a
video with its sound, from the replay's start to its end (the instant replay: from when you open it
to when you leave it, as you watched it). A bar along the foot shows the key while a replay plays. It is written when the replay ends: an MP4 (1920x1080,
H.264 and AAC, made with Windows' own encoders) in the user folder's `videos`, named
`replay_<date>_<time>.mp4` (`instant_replay_...`). Off: no video is made (each replay's costs a
little: the picture read back and encoded while it plays).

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

**COM goalkeeper**: the COM's strength steers its outfield players only; its goalkeeper plays by
his own goalkeeping values. *Original* leaves them as the game has them (its best keepers are
*Strong*). *Weak*, *Average*, *Strong* or *Superb* sets the COM's goalkeeper so in every match and
mode, e.g. a strong keeper behind weak players (COM strength 0). From the next match.

**Line-up before the match**: before every match you play (not the shoot-out alone), after the
team choice and before the match-up (teams, stadium, announcer), the LINE UP screen: starters and substitutes, formation, tactics.
The lever up and down moves the cursor freely over starters and bench; ENTER (short pass) picks a
player (orange), ENTER on another swaps the two (two starters swap places, a starter and a
substitute swap in and out, two substitutes their order); ENTER on the same one or CANCEL lets go. Start when ready. Here
the whole bench may come in and it does not count as substitutions (LAST shows the match's three
or five). Left and right change the formation: left goes round the team's own (its first
and its tactics'), right to the next of all 63; the starters take the new formation's places. Your team's next line-up starts
as your last one ended (formation and starters). In the Arcade Cup and SEGA Cup, the line-up comes before the bracket
for the first match only; after a match the bracket comes first, then the line-up. With *Time limits* off it waits for you, else 30 seconds. The setting *Line-up before
the match* (Game page): *Auto* shows it; *With Start* does not, and Start during the walk-on opens
the half time's CHANGE PLAYERS instead (PRESS START TO SWITCH PLAYERS at the bottom).

**Overall**: every line-up (LINE UP, CHANGE PLAYERS) shows each player's overall right of his
strong foot (R/L): 10 to 99, from his ability values in the game's data, weighted by what the
position needs (a defender's defending, a forward's shooting and heading, a midfielder's passing and
playmaking; a goalkeeper's: his goalkeeping values only). It is the overall for the place the line
stands on: a goalkeeper put up front shows a low one. Green from 80, red under 60. His cards follow his name.

**Squads**: *Complete* puts every player of a team's squad on the bench (most teams have 29
players, so 18 substitutes; Japan has 16), the COM's too. CHANGE PLAYERS shows five substitutes at a
time; moving the cursor past the fifth pages on (*6-10/18* beside SUBSTITUTE). The substitutions
allowed stay as set. *Original*: eleven and five, as the game has them. From the next match.

**Changing players during the match**: press Start while playing: at the next stoppage (throw-in,
goal kick, corner, free kick, penalty, or the kick-off after a goal) the CHANGE PLAYERS screen
comes, then the set piece is taken, the crowd's sound as before. Until then *CHANGE PLAYERS AT THE
NEXT STOPPAGE* stands below the clock; Start again takes the wish back. The clock stands still
meanwhile. (The game's own walk-on of the substitutes is shown at half time only.) On CHANGE
PLAYERS (at half time too) lever left and right change your formation as on the line-up; your
team plays it as the screen ends.

**Substitutions**: how many players each team may bring on in a match, at half time and at the
stoppages together: *Original (3)*, as the game's half time allows them, or *5*. One change takes
at most three, as in the game. CHANGE PLAYERS shows what is left at LAST (a pair of a starter and
a substitute counts one; undoing it gives it back), the line below the clock as "(2 LEFT)". With
none left the screen still opens, and refuses another pair. The line-up before the kick-off is free.

**Match clock**: the clock at the top. *Original* shows a half's time left, as the game has it
(01:30 down to 00:00, then LOSS TIME). *Football* shows a real match's time, however long a half
lasts: the first half from 00:00 to 45:00, the second from 45:00 to 90:00, the added time and a
golden goal counting on (46:20, 91:05). The goals' list during the match gives each goal's minute
(21', in added time 45+2'); the statistics at half time and at the end give the minute too (a goal
in added time as 45 or 90). At once, from the menu as well. With *Time limits* off the clock stands
still at a throw-in, goal kick, corner, free kick or penalty until the ball is played (you may hold
it as long as you like).

**Offside**: *On* (in every preset) keeps the game's offside rule: a player in an offside position
when the ball is played to him is called offside, a free kick for the other side and its replay.
*Off*: the referee never calls offside; everything else, the players' play too, stays the game's
(an offside trap then does nothing). At once, also during a match.

**Draws**: what happens when a match against the COM, or of two players, is level at the end.
*Golden goal + penalties*: extra time as in football: the final whistle, a break (CHANGE PLAYERS
with Start, as at half time), two halves of extra time with a break between them, each a third of a
half (90-105 and 105-120 on the football clock; with Match length 2×, 1 minute each); a goal in
either ends the match (golden goal). Still level: a penalty shoot-out, five each, then one each
until there is a winner. The breaks are headed *Extra time* (the half time's screen, its title in
the game's lettering).
*Penalties*: the shoot-out at once. Both always end with a winner; won against the COM, the Arcade
Cup goes on to the next round. *Original* is the cabinet's test menu setting (a new cabinet: a
draw, and *Continue?* against the COM). The league keeps its draws (a point each). The cabinet's
own setting stays as it is. From the next match.

**Stadium**: where the matches are played. *Original* is the game's choice: in the Arcade Cup by
your team's confederation and the round (small stadiums first, the final in a big one), for two
players the four small ones in turn, the league always Sun Light Stadium. *Random*: another of all
18 stadiums for each match. Or one stadium for every match. The six *Original Stadiums* are the
player card's own stadium (three sizes, each also with a roof), which the game shows only with a
card. From the next match.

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
  the window's size (3× on a 1440p display, 5× on 4K), at most what your graphics card manages
  ("Auto (up to 4× here)": an RTX 3060 4×, an RTX 5070 Ti 8×, a Steam Deck 2×). It watches the graphics card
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

## Exhibition and league

After Start on the title the main menu offers **ARCADE CUP**, **SEGA CUP**, **EXHIBITION**,
**RANDOM SELECTION**, **SCENARIOS**, **PENALTIES**, **TOURNAMENT**, **LEAGUE** and **QUIT** (ends the program).

**SEGA Cup** is the Arcade Cup's INTERNATIONAL CUP of 16 teams without its play-off: you choose
your team as for the Arcade Cup, the game draws the other 15 and the cup begins at its bracket's
first round. Only your matches are played (a second player can join as in the Arcade Cup), the
others are the game's own results. Every match is decided: extra time with golden goal, then penalties. A loss
offers CONTINUE as in the Arcade Cup.

Each COM team of the SEGA Cup plays at its own level. Before the first match the bracket waits
with each COM team's level in its cell: **ARC** (ARCADE, as in the Arcade Cup), **LV0** to **LV4**
(LEVEL 0 to 4, as in the league) or **RND** (RANDOM, a level drawn anew for each match). Lever
up/down chooses a team (first your first opponent; the line below names it and its level),
left/right its level; Start or a short pass kicks off. On the SEGA CUP line in the main menu, lever
left/right chooses the level all COM teams start with there; it is kept for the next start
(`user\sega_cup_vs4.toml`).

In the team choice of the exhibition, penalties, tournament and league the COM column has
**RANDOM** below LEVEL 4: that COM plays each match at a level drawn anew.

In the exhibition, penalties, tournament and league each country can be chosen once (no mirror
matches): a country taken already is refused ("Taken: choose another one.").

**Exhibition** is one match of any two teams: for each side you choose PLAYER or COM (with the
COM's level) and a country, as in the league, then the match-ups come and the match starts. Player against player,
player against the COM and the COM against the COM (to watch) all work. A draw is decided as
*Draws* says; the stadium and time of day are those of the settings. After the match the main menu
comes back; cancelling the team choice goes back to it too.

**Random selection** is one match of two squads drawn from the world's players. You choose each
side as for an exhibition (PLAYER or COM, the COM's level, a country): the country gives the side
its kit, flag and name only. Then each side sets its filters, in two columns (side 1 left): a person
sets their own column; against the COM player 1 sets the COM's column after their own; COM against
COM player 1 sets both. Lever up/down chooses a line, left/right its value:

- **FILTER** SET or RANDOM: RANDOM shows "?" on every line and draws them with the squads.
- **FORMATION**: any of the game's 63 (it starts at the country's own). Each side keeps its own,
  also with the same country on both sides (side 2 then plays in its away kit).
- **POOL 1** to **POOL 4**: ANY, a continent or a country. A pass on the line opens the flags of
  all countries (columns as in the team select): a pass takes one, a shot goes back. A shot on a
  POOL line sets it to ANY.
- **ATTRIBUTE**: ANY, SPEED, SHOOTING, PASSING, TECHNIQUE, DEFENCE, HEADING, STAMINA.
- **BUILD**: ANY, TALL, SHORT, STRONG, SLIM.
- **READY** (a pass; a shot takes it back).

With both READY, a squad of 23 is drawn for each side (no player in both; when a pool has too few
players it is widened), its best eleven start in the formation, and MATCH UPS announces a SPECIAL
MATCH. At the walk-on each team is shown on its own, with its **superstar**: his overall and
"???", then his name and position, then his celebration. After the match the main menu comes back.

**Scenarios** are famous matches of 2004 to 2008, taken up in their second half. The list (lever
up/down; a pass plays, a shot goes back to the main menu) shows each scenario's goals reached
(0/3 white, 1/3 bronze, 2/3 silver, 3/3 gold); the right side tells its story, its three goals and
its difficulty; bottom left, the goals reached over all scenarios. You play the scenario's side
against the COM. The match starts at the scenario's minute and score, with its situation: a
kick-off, a corner, a free kick or a penalty, taken by the player who took it. On the pitch are the
players who played at that minute (after the substitutions and sendings-off until then), as far as
the game's 2006 squads have them: a player missing from them is stood in for by the squad's own
player of that place. The match must be won before the final whistle; a draw is not enough. Then
its result: the goals reached (a pass plays it again, a shot goes back to the list). The goals
reached are kept in `user\scenarios_vs4.toml`.

**Penalties** is a penalty shoot-out only: the teams are chosen as for an exhibition, then the
shoot-out begins at once (no huddles or kick-off): five each, then one each until there is a winner.
No replay or highlights after the deciding kick: the winner's cheers, then the main menu.

**Tournament** is a knock-out cup of 4 or 8 teams, chosen as for the league. The first round pairs
the teams in the order chosen (1-2, 3-4, ...), then the winners play on to the final. Every match
is decided: extra time with golden goal, then penalties. As in the league, a pass on the table plays the next
match (or watches it, COM against COM) and a shot simulates it (a simulated draw is decided by a
coin). At the end the final's winner is the champion. The table is the cup's bracket: the
rounds' columns with each team's flag and goals, the next match lit, a match's loser grey, a
player's team tinted (player 1 red, player 2 blue), the champion gold. Before each match the
announcer calls its round (quarter-final, semi-final, final).

A league
has 2 to 8 teams; for each you choose PLAYER or COM (with the COM's level) and a country. The
table shows who plays each team (**C** the COM, **P1**, **P2**, ... the players), every team's goals
scored (GF), goal difference and points, and the results against each team (headed by its code); a pass goes on to the next
match, a shot simulates it (see below). With time limits off the table waits for you. Teams are ordered by points, then goal difference, then goals scored, then the matches
among the teams still level.
On the league's first screen the lever up or down switches **HOME AND AWAY** on or off: on, each
pair meets twice, the second time with the other team at home. In the table a row's results are
that team's home matches (its column, its away matches).
The table shows each team's flag and tints the rows (the leader gold, player 1 red, player 2 blue,
other players green). The lever left or right turns to the **fixtures**: every round's matches,
home team first, with their results and the next match lit; with home and away the second legs'
rounds are marked * (more than 7 rounds take two pages), and on to the **statistics**: each
team's matches, wins, draws, losses, goals for and against and its last five results (W, D, L).
When the league's last match (or the tournament's final) makes a team champion, that match ends
with the Arcade Cup's ceremony for it: the trophy, CONGRATULATIONS and the team's cheers; a champion who did not play the last match, or teams level at the
top, get the table alone.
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
| Switch player (extra button) | A | U |
| Through pass / Keeper out (extra button) | S | O |
| Coin | 5 or C | |

Gamepad (of the controllers in use, the one connected first is player 1, the next player 2): left stick = lever, A/Cross short pass,
X/Square long pass, B/Circle shoot, RT/R2 dash, d-pad left / up / right
tactics up / middle / down (in LINE UP and CHANGE PLAYERS the d-pad moves the cursor), Start/Options start.
That is *FIFA style*; *PES style* (Controls, Gamepad: each player's button layout) has B/Circle long
pass, X/Square shoot and RB/R1 dash, the rest the same. Choosing a layout sets all of that player's
buttons; change any and it reads *Custom*. A button is on one of a player's controls only: chosen for another, it is taken from the one it was on.
The extra buttons (Gameplay page): LB/L1 switch player (held with Short pass: a one-two), Y/Triangle
with the ball a through pass (held: the teammate runs first, an arrow over his head, the ball goes
when you let go; a step or two past the offside line he stops running on; with LB/L1 held a high
one, sailing into his run), Y/Triangle held without the ball: your goalkeeper comes out.

This program's own: **Esc** (or the PS/Guide button, or Back+Start together) opens the menu; **P** or
**Back/Share/View** pauses (in a match: opens the match's options, below); the coin on a gamepad is a click on the touchpad (PlayStation) or the Share/Capture
button (Xbox Series, Switch). Each coin makes the game's coin sound, a short click.
F11 or Alt+Enter: full screen. F12: screenshot. F2: the cabinet's test menu.

**Save state**: while paused, **Y** (gamepad Y/Triangle, or the Y key) saves the game's state,
wherever you are (menus, league table, a match). "State saved" confirms it, and the game asks
**Quit the game?**: Y quits, any other button goes back to the game. When the game starts next,
it asks **Resume save state?**: Y resumes it, any other button starts the game as usual and
deletes the save state. There is one save state; a new one replaces it.

**In a match** (kick-off to the final whistle) **P** or **Back/Share/View**, and a person's **Start**,
open the match's options, the game standing still:

- **Resume**.
- **Substitutions**: the CHANGE PLAYERS screen at the next stoppage (again: *Substitutions:
  cancel*). In the walk-on before the kick-off Start still asks for it at once. When one of your
  players is sent off (red, or a second yellow), CHANGE PLAYERS comes by itself before the free
  kick or penalty, the player already shown sent off (he can still swap places).
- **Instant replay**: the last 30 seconds again, from their start, seen first with the match's
  own camera. LT / RT held (keyboard: the lever left / right): backwards / on twice as fast; the
  right stick left / right turns the view round the ball (all the way round), up / down
  brings it nearer / farther; LB/RB (keyboard: Switch / Dash): a frame back / on; A (Short pass): stop and
  go on; X (Long pass): the next camera (the game's replay camera, then five more; the view as
  that camera has it again); Y (Keeper out, or F12): a screenshot of the picture as it stands (in
  the screenshots folder beside the settings); D-pad down (cursor down): the replay saved as a
  video as you leave it (see Replay videos); Start, Back or P: back to the match, at the very
  moment you left it.
  A bar along the foot of the picture shows these. Not in a goal's replay, the half time or
  CHANGE PLAYERS (greyed).
- **Save state**: as above; "State saved", and the match goes on.
- **Abandon match**: after a question, the match ends. Against the COM it counts as lost 0:3; between
  two players, or the COM against the COM, it isn't counted (the competition stays where it was,
  the league plays that match again).
- **Settings**: what takes at once - **Camera distance** (as on the Gameplay page) and the match
  display's parts: **Player names**, **Tactics**, **Radar**, **Scoreboard**, **Player markers**,
  **Power gauge** (each on or off; the picture behind the menu shows it at once, the match stays
  where it was).
- **Quit VS4 v.2006**.

The other settings (they take at the next match or start) and the test menu are on the menu
outside a match, or F2. The left stick moves through the menu as the d-pad does.

**Suspensions**: in the league, tournament and the cups, a player of a person's team who is sent
off misses the next matches: after a red card 2, after a second yellow 1 (yellow cards are not
added up). He sits dimmed on the bench and can't come on; was he in your starting eleven, a bench
player takes his place (one of his position first). A match quit without counting doesn't count
as served. Back in the main menu, all suspensions end. The COM's teams have none.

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

A player's line can also give him the head (face, hair, skin) of another player of his team,
`face = <index>`, where the names put players in other places than the game has their heads. The
names that come with the program swap Germany's Lehmann and Kahn this way.

The same file can rename the stadiums and change their capacity, one section each, named as for
*Stadium* in `settings_vs4.toml`:

```toml
[stadium.rose_brick]
name = "Rose Brick Park"   # up to 30 characters
capacity = 25000           # 100 to 200000
```

The walk-on before an Arcade Cup or two players' match shows the stadium and its capacity at the
bottom; the league's matches show them on the game's MATCH UPS screen. Both use the file's names
with *Edited data*.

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
  stick is the lever, A short pass, X long pass, B shoot, Y through pass, LB switch player, R2 dash. The Steam button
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
