# In-game check: light between levels and daylight at entrances

Run on 2026-12-28 on Windows (Dwarf Fortress 53.18, DFHack 53.18-r1, Direct3D 9
glow). Steps 1 to 6 matched. Step 7 showed a bright line at the entrance, which is
fixed; the step was run again after the fix and has no line. For step 8, the
entrance was dug in the test fort and had a ramp, not a flat doorway.
The expected light below comes from running the plugin's solvers on this scene's
layout outside the game. Run the steps again after changing either feature.

It takes about 15 minutes. `demo/dflight-levels.lua` carves a small scene into
solid rock and moves the view for each step.

## Before you start

1. Use a copy of the game with `df-lab` in its folder path (the script refuses
   any other) and a throwaway fort. **Never save it afterwards.** The fixture
   mod is not needed.
2. Copy `demo/dflight-levels.lua` to `dfhack-config/scripts/` in that copy.
3. Load the fort, then type in the DFHack console:

       enable dflight
       dflight
       dflight-levels setup

   `dflight` should say `glow on` with `active d3d9` or `active sdl`. If it says
   `unavailable` or `active none`, stop: step 7 needs the glow.

Setup pauses the game. Keep it paused. Changes can take a second to show.
Zoom out until all the rooms fit. The torches are test lights: they give light
but have **no picture**. Take a screenshot of each step.

The rooms, on every level that has them:

    A  shaft, torch at the top     B  shaft, torch at the bottom
    C  staircase, torch at the top D  ramp, torch at the top
    E  solid floor under a torch
    F  hatch under a torch         G  bridge under a torch
    H  two halves, a hole in each, torch in the left half
    I  open sky on the left, indoor staircase in the middle

    +---+---+---+---+---+
    | A | B | C | D | E |
    +---+---+---+---+---+
    | F | G | H | I |
    +---+---+---+---+

"Dark" means the same even, very dim level as the other dark rooms, not black.

## Steps

### 1. The torch level: `dflight-levels 1`

- **See:** amber light in A, C, D, E, F, G and the left half of H. Pale daylight
  in I, fading to the right. B is dark, because its torch is four levels down.
- **Failure:** the right half of H is lit (light went down one hole and up the
  other), or B is lit, or a room with a torch is dark.

### 2. One level down: `dflight-levels 2`

- **See:** an amber pool in A, C and D, brightest in the middle and all three
  alike. In H the pool is left of the middle. A pale, not amber, pool in I.
  B has a small, faint pool (its torch is three levels below).
  E, F and G are dark.
- **Failure:** A, C, D, H or I is dark; E, F or G has any light; a pool sits
  away from its opening, or light shows in the rock between rooms.

Now type `dflight-levels open`, look, then `dflight-levels close`.

- **See:** open: F and G light up like A. Closed: both go dark again. Judge the
  light only; the hatch and bridge pictures are one level up.
- **Failure:** no change, only one of them changes, or light stays after closing.

### 3. Two levels down: `dflight-levels 3`

- **See:** only A, B and C exist here. All three have the same amber pool,
  smaller and dimmer than A had in step 2.
- **Failure:** one is dark, clearly different from the others, or as bright as
  in step 2.

### 4. Three levels down: `dflight-levels 4`

- **See:** A and C have a small, faint pool. B is the brightest, like A in step 2.
- **Failure:** A or C is dark, or B is not clearly brighter than both.

### 5. Four levels down: `dflight-levels 5`

- **See:** B is lit by its own torch. A and C are dark: light stops after three
  levels.
- **Failure:** A or C has a pool, or B is dark.

### 6. Daylight down a staircase: `dflight-levels 6`

This is the level of step 2 again. Look at I, then type `dflight time 0`, look
again, and go back with `dflight time 0.5`.

- **See:** at noon a pale pool around the stairs in I. At midnight I is dark,
  while A, C, D and H do not change.
- **Failure:** I is dark at noon or lit at midnight, or an amber room changes.

### 7. Daylight at an entrance: `dflight-levels 7`

    sky  +------+
    sky  | side |
    sky  +--  --+
    sky  corridor ........................ far end
    sky       |  | +--------+
    sky       |  | | sealed |
               passage

Compare `dflight bounce 0`, `dflight bounce 50` and `dflight bounce 100`,
waiting a second after each.

- **See, at 0:** daylight fades out about six tiles into the corridor. The side
  room and the passage are dark.
- **See, at 50:** a faint warm fill carries on past that, through the doorway into
  the side room and round the corner into the passage. It is gone roughly 13
  tiles into the corridor. The far end and the sealed room stay dark.
- **See, at 100:** the same, a little stronger and reaching about 19 tiles in.
- **Failure:** 0 and 100 look the same; the sealed room or the far end is lit;
  walking in from the sky, any tile is brighter than the one before it, or there
  is a visible bright edge at the entrance.

### 8. Clean up, then a real fort

Type `dflight` and keep the text: its map update times are not yet measured
for views like these. Then `dflight-levels stop` removes the test lights and
restores your settings.

The scene sets its own "outside" flags, so also look at a place the game made:
a dug entrance and an indoor staircase or channelled hole near a light in any
lab fort, at noon (`dflight time 0.5`).

- **See:** the same behaviour as in steps 2 and 7.
- **Failure:** light through a floor, a dark hole below a bright room, or a bright
  edge at the entrance.

Finish with `dflight time auto` and quit **without saving**.

If the game closes before `dflight-levels stop`, set `ambient`, `bounce`, `glow`,
`daynight` and `shadows` again by hand: setup printed your values.

## What to report

For each step: pass, or what you saw instead, with the screenshot. Add the
`dflight` text from before setup and from step 8.

Not covered here, unit tests only: undiscovered openings and magma seen from above.
