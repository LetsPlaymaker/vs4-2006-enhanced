# Changes

## 1.5

### New

- **RANDOM SELECTION** (main menu): a match of two squads drawn from the world's players. For each
  side you choose PLAYER or COM (with the COM's level) and a country, whose kit, flag and name the
  side plays in. Then each side sets its filters:
  - **FORMATION**: any of the game's 63.
  - **POOL 1-4**: ANY, a continent (EUROPE, AFRICA, ASIA, NORTH AMERICA, SOUTH AMERICA, OCEANIA)
    or countries. A pass on a POOL line opens a grid of flags; a shot on it sets ANY again.
  - **ATTRIBUTE**: ANY, SPEED, SHOOTING, PASSING, TECHNIQUE, DEFENCE, HEADING or STAMINA.
  - **BUILD**: ANY, TALL, SHORT, STRONG or SLIM.
  - **FILTER RANDOM** hides all of them ("?"); they are drawn only with the squads, for a full
    surprise (meant for the COM's side, open to yours too).
  - With both sides READY, two squads of 23 are drawn (no player twice), the best eleven start, and
    the match is announced as a SPECIAL MATCH.
  - Each side plays its own formation, also with the same country chosen twice.
  - At the walk-on each team's **superstar** is shown on his own: SUPERSTAR, his overall and "???",
    then his name and position, then his celebration. Players with their real faces in the game
    are preferred as superstars.
- **SCENARIOS** (main menu): 19 famous matches of 2004 to 2008, taken up in the second half. Each
  starts at its minute with its score and its situation (a kick-off, a corner, a free kick or a
  penalty, with its taker). The players on the pitch are those who were really on it at that
  minute, after the substitutions and sendings-off until then, as far as the game's 2006 squads have
  them. A close-up shows one player of each side first; MATCH UPS shows the real stadium and
  crowd.
  - You must win before the final whistle (a draw is not enough).
  - Each scenario has **three goals** (win; a score; a scorer). The list shows how many you have
    reached: 0/3 white, 1/3 bronze, 2/3 silver, 3/3 gold; below it, the sum over all scenarios.
  - The scenarios: EURO 2004 final Portugal - Greece, France - England, Netherlands - Czech
    Republic, Portugal - Greece (opener), France - Greece; World Cup 2006 Brazil - France,
    Australia - Japan, Italy - Australia, Germany - Poland, England - Ecuador, Spain - France;
    England - Argentina 2005; Ivory Coast - Cameroon and Cameroon - Egypt (World Cup qualifiers
    2005); Egypt - Senegal (Africa Cup 2006); Australia - Uruguay (play-off 2005); Turkey - Czech
    Republic and Germany - Turkey (EURO 2008); Egypt - Cameroon (Africa Cup final 2008).
  - Your progress is kept in `user\scenarios_vs4.toml`.

### Changed

- **Overall by position**: a player's overall now weighs what his position needs (a defender's
  defending, a forward's shooting and heading, a midfielder's passing and playmaking; a goalkeeper
  only his goalkeeping). It is shown for the place he stands on in the line-up: a goalkeeper put up
  front shows a low value there. Values at a player's own position are a little higher than in 1.4.
- **The announcer** calls RANDOM SELECTION a "Special Match" and the league a "VS4 Championship".
- **Heads by name**: a line of `names_edited.toml` can give a player the head (face, hair, skin) of
  another player of his team: `face = <index>`. The names that come with the program swap Germany's
  Lehmann and Kahn this way, who had each other's heads. **Updating:** your own `names_edited.toml`
  stays as it is; to have the swap there, change the two lines of team 4 as
  `names_edited.example.toml` shows.
- **Auto's resolution fits strong graphics cards**: how far Auto may go on your card was estimated
  too low for fast cards. Measured at night (the heaviest scene): an RTX 5070 Ti draws 8× in 6 ms a
  frame, about 3.4 times as fast as an RTX 3060 (the RTX 50 cards are much faster at this game's
  pixel work than games' benchmarks say). Now: RTX 5070 Ti, 5080, 5090 up to 8×, RTX 4090 and
  5070 7×, RTX 3070 and 4070 5×; an RTX 3060 stays at 4×, an RTX 2060 at 3×, a Steam Deck at 2×.
  Auto no longer stops at 4× on its own (on a 4K display it can take 5×, where the card has room).
  **Updating:** settings made by 1.2 to 1.41 get the new limit once at the first start (the
  launcher says so); everything else of yours stays.

### Fixed

- Test runs only (`--timeout`): ending a run during a goal's replay crashed (the replay's video was
  finished twice at once). Not reachable when playing.

## 1.41 (1.4.1, hotfix)

- **The game builds again**: in 1.4, building the game failed at the end on the player's PC
  ("The game could not be built: linking failed", `undefined symbol: MFCreateMemoryBuffer` and
  more). The replay videos use Windows' Media Foundation, and its libraries were missing from
  the build the installer does. Nothing else changed from 1.4.

## 1.4

### New

- **Replays as videos**: while a replay plays (a goal's, a chance's, the highlights after the final
  whistle, the instant replay), **D-pad down** (the cursor key down) saves it as a video with its
  sound: the whole replay, from its start to its end, an MP4 (1080p, H.264 and AAC, Windows' own
  encoders) in the user folder's `videos`; a bar along the foot shows the key. Setting *Replay
  videos* (on).
- **The match display's parts on or off**: Player names, Tactics (and formations), Radar,
  Scoreboard (score and clock), Player markers (P1, P2, COM, the bar beside them) and the Power
  gauge over a name (a pass's, a cross's, a shot's power), each in the settings and in a match's
  Settings, at once: the picture behind the menu shows it, the paused match stays where it was.
- **A match's options menu**: in a match (kick-off to the final whistle) the pause control
  (**Back/Share/View**, **P**) opens the menu, and so does a person's **Start** (Enter for player 1):
  **Resume**, **Substitutions** (the CHANGE PLAYERS screen at the next stoppage, as Start was in
  1.3; set, it reads *Substitutions: cancel*), **Instant replay**, **Save state**, **Abandon
  match**, **Settings** (what takes at once: the camera distance and the match display's parts) and
  **Quit VS4 v.2006**. The other
  settings and the test menu only outside a match (or F2): they take at the next match or start.
  The left stick moves through the menu as the d-pad does. The game stands still while it is open. Outside a match the pause control pauses as
  before (Pause + Y: save state). In the walk-on before the kick-off Start still asks for the
  change before the kick-off. When a person's player is sent off (a red card or a second
  yellow), the CHANGE PLAYERS screen comes by itself before the free kick or penalty, the
  player already shown sent off (as after the kick he is).
- **Instant replay**: the last 30 seconds as the game's own replay (its REPLAY lettering; it
  begins up to 30 seconds before the menu was opened), from the options menu, in play and at a
  stoppage (not in a goal's replay, the half time or CHANGE PLAYERS). It begins with the match's
  own camera, as you were playing; X goes on to the game's replay camera, then five more. A bar
  along the foot shows the controls. Gamepad: LT / RT (held) play it backwards / on twice as
  fast (the players' movements stay smooth), the right stick turns the view round the ball (left,
  right: all the way round, the stands on every side) and brings it nearer or farther (up, down;
  the players' shadows stay however near),
  whatever the camera (X sets it back), LB and RB a frame back / on (and stop), A stops
  and goes on, Y takes a screenshot (as F12; also paused); Start or Back returns to the match at
  the very moment it was left (no kick-off).
  No commentary in it. At its start and end the picture stands; it ends only when you leave it.
  The keyboard: the lever (on: twice as fast), Switch / Dash a frame, Short pass stop, Long pass
  camera, Start or P back. Your save state is not touched.
- **Abandon match**: from the options menu, after a question. Against the COM the match counts as
  lost 0:3 (the league's table, the tournament's and cups' brackets go on from there); two players,
  or the COM against the COM: not counted (the league plays the same match again, the
  competition stays where it was). Not in the title's demo.
- **Suspensions**: a player of a person's team sent off is suspended: a red card for 2 matches, a
  second yellow for 1 (yellow cards are not added up over matches). In the league, tournament and
  both cups. A suspended player sits dimmed on the bench (he can't come on); was he in your
  starting eleven, a bench player takes his place, one of his position first. A match served is
  counted at the walk-on; a match quit without counting is not served. The suspensions end when
  the competition does (the main menu) and are kept in a save state. The COM's teams have none.
- **High through pass**: with the ball, **LB/L1 held + Y/Triangle** (keyboard: Switch player + Through
  pass): the game's lofted pass, rising at 25 degrees, sails down into the teammate's run (a few
  steps before he meets it). Y held sends him running first, as with the low one. With the
  *Extra buttons* setting on.
- **Each player's overall** on the line-ups (LINE UP before the match, CHANGE PLAYERS, the half
  time's), right of his strong foot: 10 to 99, the mean of his ability values in the game's own
  data times 11 (a goalkeeper's: his three goalkeeping values), green from 80, red under 60. A
  player's cards stand right after his name now (they were where the overall is).
- **A new ball, Telstar (Inv.)**: the Telstar with its colours turned round (white with black
  patches), in the settings' *Ball*.
- **Skipping a replay, the cheers or the highlights** works for any person playing in every mode
  (it was the league only): a COM goal's replay could not be skipped in the SEGA Cup.
- **Performance diagnostics in `user/log.txt`**: the `[perf]` lines name what was on the screen
  (play, a corner, a goal's replay, CHANGE PLAYERS, the menus), and every 10 minutes a summary
  says how many frames came on time, which scenes lost frames, how fast the processor ran then
  and how busy the machine was. For reports of stutter.

### Changed

- **Penalties without the tactics boards**: at a penalty and in the shoot-out the match display
  leaves out both sides' tactics rows (names and radar stay).
- **A newer press counts**: with a long pass chosen but not yet kicked, a press of another pass or
  shot button (or Y) takes its place at once (it was lost while the first waited).
- **Matchups**: the announcer's matchups call ends when you click on.
- **Controls, the button layouts** (FIFA style, PES style, Custom for each player) now lay out the
  whole pad as the two games do. *FIFA style* (the default): A pass, X long pass, B shoot, Y through
  pass, LB switch player (LB + pass: one-two, LB + Y: lofted through pass), **RT dash** (it was RB),
  the d-pad tactics. *PES style*: A pass, B long pass, X shoot, Y through pass, LB switch player,
  RB dash. Choosing one sets all of that player's buttons; change any of them and it reads Custom
  (before, only the passes and the shot counted: a player bound all anew with the passes where
  they were still read *FIFA style*). A controls file from 1.3 has RB for dash and so reads Custom:
  choose a layout to take it. **A button or key is on one of a player's controls only**: chosen for
  another, it is taken from the one it was on (a notice says so). A file with a button on two (both
  acted at once) has that player's controls set anew on starting: the pad's PES style, the keyboard's
  and other controllers' defaults. And a pad's buttons are named as it prints them (A or Cross, LB or L1, RT or R2,
  D-pad up, Left stick L/R) instead of SDL's names ("rightshoulder", "leftx"). The page says what
  the extra buttons do together. In the instant replay a gamepad's
  LB / RB step a frame back / on whatever they are bound to (dash on RT winds it on, no step).
- **Through pass softer**: the low through pass (Y, and the one-two's return) comes into the
  runner's stride a little slower than his sprint (it ran away from him before), at most 0.38 a
  frame (0.5) and at most 18 units ahead of him (24).
- **Through pass held, offside**: the teammate sent running (Y held, or the one-two's passer) stops
  a step or two past the offside line (the other side's last but one player, the ball or the
  halfway line) instead of running on; the game's players take him back. With *Offside* off he
  runs on.
- **The goals' list at the kick-off** (the score and the scorers at the foot), and the scorer's
  line in a goal's replay (*REPLAY Goal!!*): his name without his position before it ("FW").
- **Through pass, the arrow**: only a teammate sent running by Y held (or a one-two) has the
  arrow over his head. A pass tapped still sends its receiver after the ball, without one (it
  came with every through pass). Y counts as held after a quarter of a second (a sixth before).
- **Extra time**: the announcer no longer calls "Half time" in the break before extra time or
  between its halves (only at the real half time).
- **Short through pass to a standing teammate** faster: it reaches him still rolling (about 0.13
  a frame, as to a runner). Before, its pace went by the way alone, and a short one starved on
  its way (8 units: about a second and a half).

### Fixed in 1.4

- **The red card's symbol on CHANGE PLAYERS**: a player sent off stood there greyed but without
  his card.
- **The tournament's bracket**: the 15 added countries showed Latvia's flag, and a slot could turn
  grey.
- **A long pass chosen while dribbling** never came: each touch of the ball started its count again.
- **Your goalkeeper's pass lost**: a pass pressed while a teammate's ball still rolled to him ran
  out before it came, and he only took the ball in. It is pressed again for him now, as for the
  outfield players, until he has it.
- **A steady beep instead of the sound**, now and then after leaving the instant replay or the
  pause menu: a state taken while the sound processor was still mixing lacked its "done" message; put
  back, the game waited for it for good and the last few milliseconds of sound played on and on.
- **A long pass after a won tackle**: with a turbo button (or quick presses) each press of the slide
  chose the long pass anew, and the game played it as soon as the ball was won. The press from the
  tackle is now dropped as the ball is won; Long pass, Short pass and Shoot then count again once
  let go for a moment (at most three quarters of a second later). In a duel, with the other side
  at the ball again, every press counts at once.
- **Through pass to a one-two's runner far too short**: a teammate near the passer but sent running
  (a one-two, Y held) was led only a few units, the ball died behind him. He is now led on along his
  run, up to its end.
- **A short crackle in the sound** as a state was taken or put back (opening and leaving the instant
  replay, a save state): the machine's clock was meant to stand still meanwhile, but the launcher's
  pause handling let it run on, and the game's sound repeated a few milliseconds. The machine now
  holds its clock itself.
- **Passes and shots pressed a moment too early were lost**: the game gives a pass, long pass or
  shot only a short count (10 to 30 frames) to begin the kick; a player still taking in the ball
  coming to him, or with his dribble's ball a step ahead, let it run out and only took the ball
  (an old weakness of the game's). Now, with *Pass ahead* on, the press is made again for him at once,
  for up to a second and a half after the first, while his side has the ball near him: he plays
  it as soon as he has it. A through pass given so too.
- **Y / Triangle pressed while the ball was still on its way to you** (a teammate's pass) did
  nothing: your player took the ball in, turned and often lost it. Now it is kept for up to a
  second and a half and becomes the through pass as he has the ball.
- *Extra buttons* changed in the in-game menu took effect only after a restart (unless *Pass
  ahead* was changed with it), and in `settings_vs4.toml` its comment stood inside the one of
  *draws*. Both since 1.3.
- Y / Triangle (Through pass) did nothing, however often pressed, with your goalkeeper's ball (in
  his hands or at his feet) and at your set pieces (throw-in, goal kick, corner, free kick): a goal
  kick waited on. There it is now the game's Short pass (with LB / L1 held its Long pass): the
  throw, kick or pass. Since 1.3.


## 1.3 (2026-12-12)

### New

- **Offside on or off**: a new setting *Offside* (Game page, launcher and in-game menu). *On*
  (every preset) is the game's rule; *Off*: offside is never called (no free kick, no offside
  replay), the rest of the match as the game plays it. At once.
- **League: home and away**: on the league's first screen the lever up or down switches *HOME AND
  AWAY* on (its hint below the row): each pair of teams meets twice, the second time with the other at home. The table is a
  cross table: a row's results are its home matches, a column's its away ones.
- **League table dressed up**: each team's flag beside its row, the headings' row orange, the rows
  tinted (the leader gold, player 1 red, player 2 blue, other players green), and with the lever
  left/right pages of **fixtures**: every round's matches with their results, the next one lit
  (with home and away the second legs marked *), and a page of **statistics**: each team's matches,
  wins, draws, losses, goals and its last five results. With Virtua Striker 2002 the headings are
  its LEAGUE CHART and STATS PER COUNTRY lettering, and every chosen team's flag shows in the team
  choice.
- **Match-ups**: before a league match the screen says DIVISION MATCH (the tournament SPECIAL
  MATCH, its final FINALE MATCH) in place of EXHIBITION MATCH, and the announcer no longer calls
  "Exhibition match" there: in the tournament he calls its round (quarter-final, semi-final,
  final, as on the Arcade Cup's map), in the league nothing (the stadium comes sooner).
- **Champion's ceremony**: the league's last match and the tournament's final end with the Arcade
  Cup's ceremony (CONGRATULATIONS, the trophy, the team's cheers) for the champion's team, when it
  played that match and is first alone; then the table as before. The announcer's "Winner!" is
  left out before it (the ceremony's CONGRATULATIONS said at the same time).
- **Controls by player**: the Controls page lists each player's controls under *Player 1* and
  *Player 2*, the button layout (FIFA/PES style) at the top of each, then the cabinet's own.
- **Draws decided**: a new setting *Draws* (Game page). *Golden goal + penalties* (in Recommended
  and Steam Deck): a level match against the COM or of two players gets extra time as in football:
  the final whistle, a break, two halves of extra time (each a third of a half, 90-105 and 105-120
  on the football clock) with a break between (both headed *Extra time*, in the game's lettering),
  a goal in either ending the match (golden goal),
  then a penalty shoot-out until there is a winner; the tournament's and the Sega Cup's matches
  too. *Penalties*: the shoot-out at once. *Original*: as the test menu sets it. The league keeps its draws. Uses the
  game's own golden goal and shoot-out; the cabinet's settings in its backup are not changed.
- **Stadium choice**: a new setting *Stadium* (Game page): *Original* (the game's choice), *Random*
  (another for each match) or one of 18 stadiums for every match, among them the six sizes of the
  player card's own stadium, which the game shows only with a card.
- **Exhibition**: a new entry of the main menu (ARCADE CUP, SEGA CUP, EXHIBITION, PENALTIES, TOURNAMENT,
  LEAGUE, QUIT):
  one match of any two teams, each played by a person or the COM, then back to the main menu.
  Draws are decided as the *Draws* setting says. After the team choice the match-ups come at once
  (the league's table of its one match is left out).
- **Penalties**: a penalty shoot-out of any two teams (the game's own, five each, then sudden
  death), from the main menu. After the team choice the match-ups come at once (no table); the
  match starts with the shoot-out (no huddles, no kick-off), the announcer calling only "PK" (not
  the teams' names and "versus" of the kick-off he would call over it); after the deciding kick
  the winner's cheers come at once (no replay of it and no "Highlights" call, as after every
  shoot-out), and the main menu has its music again.
- **Tournament**: a knock-out cup of 4 or 8 teams from the main menu, every match decided (extra
  time with golden goal, then penalties), shown as a bracket (quarter-finals, semi-finals, final, champion)
  with each team's flag beside its name, the headings' row orange, a person's team tinted as in
  the league table (player 1 red, player 2 blue) and the champion gold; the final's winner is the
  champion. The team choice of 8 keeps its grid below TEAM SELECT and above the tables (its rows
  lower), each team's flag in its own row.
- **SEGA Cup**: the Arcade Cup's INTERNATIONAL CUP of 16 without the play-off: choose your team,
  the game draws the other 15, and you start in the first round of its bracket. Every match is
  decided (extra time with golden goal, then penalties). Each COM team has its own level: before the first match the
  bracket shows each one's (ARCADE as in the Arcade Cup, LEVEL 0-4 or RANDOM), lever up/down chooses
  a team, left/right its level, Start kicks off. Lever left/right on its line in the main menu sets
  the level they all start with (kept for the next start). The match waits behind the bracket
  until it is gone (it crashed when the bracket stayed long: no room for the versus pictures).
- **Music of 2002**: the Sound page's *Music* chooses 2006 (the game's own), 2005 (the title and
  team select of the Rev A image, as *Music of 2005* before) or 2002: with Virtua Striker 2002 beside
  the game's image, its music in the team select and main menu, the highlights after each match, a
  won and a lost match and the attract (its GameCube streams made into the game's ADX as it starts,
  about 2 s). The title (with the announcer's call) and the cup's own pieces stay. An old settings
  file's `music_2005 = true` is read as 2005.
- **Half-time music by the score**: a new setting *Half-time music* (Sound page, with Virtua Striker
  2002): *2002 (by score)* plays one of its two half-time pieces for a lead or one of its two for a
  deficit, by your score (level: any of the four), drawn anew for each half time. *Original* in every
  preset.
- **Ad boards**: a new setting *Ad boards* (Game page, launcher and in-game menu) for the boards
  round the pitch: 2006 (the game's own), 2005 (those of the Rev A image beside the game's), 2002
  (Virtua Striker 2002's, which the game's disc has too), SEGA (SEGA's alone) or Sonic (Sonic Team,
  Sonic and Phantasy Star Online). From the next start; 2006 in every preset.
- **Line-up before the match**: before every match a person plays (not a shoot-out alone), after the
  team choice and before the match-up (the teams, the stadium, the announcer), the **LINE UP**
  screen: starters and substitutes (formation and tactics shown), the whole bench to choose from and free
  of the substitutions' count (LAST shows the match's three or five). Start when ready; with *Time
  limits* off it waits. It is the game's own screen for a suspended player (its card game's), titled
  "Line Up" in the game's lettering, the announcer calling it as the change of players (not
  "Suspension"); each side changes its own players with a free cursor: the lever up and down runs
  over the eleven and the bench (round), ENTER picks a player (an orange bar), ENTER on another
  swaps the two at once: two starters their places, a starter and a substitute, two substitutes
  their order (the game's screen went to the bench after each pick, so starters could not swap;
  and it let a side pick among its suspended players only, so the right side's change landed in
  the left team); the starters are drawn as at half time (the game's screen drew all but
  a suspended player dim, so the side looked greyed out, its cursor unseen). A new setting *Line-up before the match* (Game page): *Auto*
  (in Recommended and Steam Deck) or *With Start* (no such screen; Start during the walk-on opens
  the half time's CHANGE PLAYERS before the kick-off, a line at the bottom saying so; in Original).
  On the LINE UP screen each side's lever changes its team's formation (the game let nothing
  change it there): left goes round the formations the team brings (its first one and its tactics'),
  right gives the next of the game's 63 (3-4-3 LINE to 5-4-1DDH FREE; the game writes SWP as "SUP"
  in places). The starters move to the new formation's places (the chart and the walk-on's DF, MF,
  FW follow; back on the team's own formation each has his own place again), the match starts with
  it, and the match-up shows it. A team's next line-up (in a cup, a league, a continue) starts
  as its last one ended: the same formation and starters, each at his place. In the Arcade Cup
  and the SEGA Cup the line-up of the first match comes before the bracket; after a match the
  bracket (with the announcer's pairing) comes first, then the line-up (it came straight after
  "Winner").
  The formation changes the same way on CHANGE PLAYERS during the match (at half time and at a
  stoppage): lever left or right; as the screen ends the team takes it (its places anew, as at the
  kick-off; a formation's tactic it was playing ends).
- **Complete squads**: a new setting *Squads* (Game page). *Complete*: every player of a team's
  squad sits on the bench (most teams have 29 players, so 18 substitutes), for the line-up before
  the match and for every change; CHANGE PLAYERS shows five of them at a time and pages through the
  bench as the cursor moves (*1-5/18* by the heading), on the LINE UP screen too. Every one of
  them wears his shirt numbers when he comes on (the game makes numbers for sixteen a side only;
  the others' are made before the match in memory of our own). The number of
  substitutions stays. *Complete* in Recommended and Steam Deck; *Original* (in Original): eleven and
  five, as the game has them.
  Every player of a complete squad has his own face (the game had faces for seventeen a side, the
  others coming on with the goalkeeper's head, or none; their faces now lie in memory of our own,
  so save states from earlier versions of 1.3 do not load).
- **Changing players during the match**: Start during play asks for the CHANGE PLAYERS screen at
  the next stoppage (throw-in, goal kick, corner, free kick, penalty, or the kick-off after a goal);
  until then the line CHANGE PLAYERS AT THE NEXT STOPPAGE stands below the clock, and Start again
  takes it back. After the change the set piece is taken as it would have been, with the crowd's
  sound (it stayed silent until the ball was played).
- **Substitutions**: a new setting (Game page, below Match clock): each team brings on at most
  *Original (3)* or *5* players in a match, counted over half time and the changes at a stoppage
  (each change still at most three, as the game's screen allows). The CHANGE PLAYERS screen's
  LAST shows what is left; the line below the clock says it too ("... (2 LEFT)"). Changing the
  line-up before the kick-off is free. The game itself allowed three at half time, its only change.
  The COM changes from half time on: at a stoppage of the first half a person's change is theirs
  alone (it changed each time with them).
- **Match clock**: a new setting (Game page, below Match length): *Football* shows a real match's
  time at the top, however long a half lasts: 00:00 to 45:00, then 45:00 to 90:00, added time and a
  golden goal counting on (46:20, 91:05); the goals' times as minutes (21', 45+2') in place of
  seconds, in the match, in the highlights after it (2nd 75' for 2nd 119sec) and in the statistics
  at half time and at the end. *Original* (the half's
  time left) in the Original preset, Football in Recommended and Steam Deck.
- **Clock stops at set pieces**: with *Time limits* off (a set piece can be held as long as one
  likes) the match clock stands still from the throw-in, goal kick, corner, free kick or penalty
  until the ball is played.
- **COM goalkeeper**: a new setting (Game page, beside COM strength): the COM's level steers only its
  outfield players, so its goalkeeper gets his own choice: Original (the game's), Weak, Average,
  Strong (as the game's best) or Superb, in every match and mode. Original in every preset.
- **Random COM level**: the team choice's COM column has RANDOM below LEVEL 4: the COM plays each
  match at a level drawn anew (0-4).
- **No mirror matches**: a country can be chosen only once in the team choice of the exhibition,
  penalties, tournament and league.
- **Stadium names**: the walk-on before an Arcade Cup or two players' match shows the stadium and
  its capacity (the league's matches show them on the game's own MATCH UPS). With *Edited data*,
  `[stadium.<name>]` sections in `names_edited.toml` give a stadium its own name and capacity.
- **Main menu**: its cursor makes the team select's sound as it moves (the game's menu had none).
- **Gameplay page**: a new settings page (menu and launcher) with its own choice *Enhanced*
  (in Recommended and Steam Deck), *Original* (as at the cabinet) or *Custom*: the player switch,
  Pass ahead, the extra buttons, time limits, offside, camera distance, markers and button hints.
- **Through pass** (Y / Triangle with the ball, an extra button): a short pass into the run of the
  teammate the player faces. Tapped, it goes when you let go; held, that teammate sprints forward
  first (the arrow of a controlled player above him) and the ball goes into his stride when you let
  go, straight and at a pace that meets him.
- **One-two** (Switch player held with Short pass): once the ball is off, the passer sprints on;
  the next pass of the one who gets it, aimed back towards him, goes into his run.
- **Switch player** (LB / L1, an extra button): without the ball, the teammate nearest the ball is
  yours until it is touched or play stops.
- **Keeper out** (Y / Triangle held without the ball, an extra button): your goalkeeper rushes out
  at once, as with Shoot held at the cabinet.
- **Extra buttons**: a new setting (Gameplay page) for Switch player, Through pass and Keeper out;
  *Off* (in Original) leaves them doing nothing, as at the cabinet.
- **Pass ahead**: a new setting (Gameplay page). A pass or shot pressed while your player is still
  kicking the ball, or while the pass is on its way (a long ball too), is kept for the player the
  ball goes to and given to him at the ball: first-time passes and shots work (the game gave such
  a press to the passer, and it was lost). *On* in Enhanced, *Off* in Original.
- **Player switch**: a new setting (Gameplay page). *Semi-auto* (in Enhanced) keeps your player
  for a moment instead of the game's switching back and forth with a pass or a loose ball under
  way; *Original (full auto)* as the game has it.
- **Line-up controls**: the d-pad moves through LINE UP and CHANGE PLAYERS (no tactics there); Y /
  Triangle goes back from the league's first screen, its team choice and the cups' team selection.
- **Match length 4x**.
- **More of the announcer**: six more of the game's unused goal calls, "Golden goal", "Lucky goal",
  the own-goal calls, "PK match", "Victory", "Welcome" in the main menu, "Nice save" or "Miracle
  save" in the replay of a save, and the main menu's modes called as they are chosen ("Exhibition
  match", "PK match", "VS4 championship", "Let's go", "Special match").
- **SEGA Cup**: a lost match is the end (no continue).
- **CHANGE PLAYERS during the match as on the line-up**: at a stoppage or at half time the cursor
  runs freely over the starters and the bench; ENTER a player, then another: two starters swap
  their places (no substitution used, a sent-off player too: his gap moves), a starter and one of
  the bench are paired for the substitution. ENTER on him again or CANCEL lets go. With a sent-off
  player picked the cursor stays on the starters; a side down to ten keeps its formation (the lever
  does not change it there).

### Changed

- **Log**: each `[perf]` line adds the processor's speed against the start's probe and how busy the
  computer was; the start names the power plan and the processor's top clock. The game asks
  Windows not to slow it down to save power.

### Fixed in 1.3

- Names on shirts after a substitution: the newcomer wore the name of the player he replaced
  (the name went by the place on the pitch, which a substitution keeps); now by the player himself.
- Presses lost while dribbling: after a short pass or a dashing dribble's touch a press of pass,
  long pass or shot could be held back up to three seconds, and every press in that time was lost;
  a player with the ball at his feet and no action under way now gets it at once.
- Through pass held (Y): the teammate who runs was chosen by a value that is not the player's
  facing, so often one behind him ran; now the one the player faces (runs towards) as Y has been
  held a moment, the way counting more than the distance.
- Through pass to a near teammate: its pace follows the way (a short one soft) and its lead is at
  most 0.6 of the way to him; it ran far past the point, often out of play.
- The announcer's "Winner!" in the exhibition, penalties and league comes with the winner's
  cheers (it waited half a second and often came on the main menu).
- A card at the stoppage of a substitution: the game counted it only after CHANGE PLAYERS, so the
  screen did not show it, a player sent off could be taken off, and the card went to the newcomer.
  Now it shows on the screen, a player sent off stays (he can still swap places), and a booked
  player who goes off keeps his card.
- A player sent off earlier could not be chosen on CHANGE PLAYERS (the cursor jumped over him).
- Through pass into the runner's stride: his pace was taken from his stride's next point (it stands,
  then jumps), so a runner often counted as standing and the ball went behind him; the ball also
  kept the kicker's swerve for the game's way, and the runner slowed to a trot once it was played.
  Now his real pace, a straight ball that meets him (still rolling a little faster than he runs),
  and he sprints on to that point until the ball is near. The through ball is a little softer.
- After a swap of places on a side down to ten, the team's places were taken anew for eleven: a
  forward could end up in goal. The CHANGE PLAYERS cursor resting on a sent-off player no longer
  repeats its sound each frame.
- After an exhibition match the league's champion call ("Winner!" and the team's name) came again
  on the main menu.

## 1.2 (2026-12-02)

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
