# Reef diver

Run `python3 tools/aquarium_diver.py` with Pillow 9.1 or newer. The default
output is `firmware/codex_pet/aquarium/assets/aq_dave.bin`. To verify without
overwriting, supply a temporary output path and compare with the checked-in bank.

Each source is a two-column, four-row RGBA sheet with 543 × 362 cells.
The artwork in diver.png supplies the eight kick phases. In actions.png the
rows contain half and full reach, mask adjustment and celebration, the two
front-facing views, hover and downward reach. KICKS and ACTIONS register
the body pivot, mouth and hand in cell coordinates. When replacing art,
check these points and the 65 positions in the native preview.
Only the binary goes on the card as `aquarium/dave.bin`.

## Swimming sheet

Adapt the user's uploaded character to an animation sprite sheet. Keep this exact reference's endearing stout middle-aged man, black hair and rounded black beard framing a small mouth, black dot eyes, friendly slightly surprised face with two eyebrows, yellow goggles pushed UP on his forehead so the entire face is visible, deep navy blue wetsuit stretched over his big round pot belly, black harness with small silver clasp, black belt and gloves, bright yellow cylindrical air tank with black straps and bright flat yellow fins. Match the original retro 2D pixel illustration exactly: compact adult proportions, simple shaded blocks of colour, slight pixelated edges, subtle blue highlights and dark contour. No 3D, no photorealism, no glossy toy, no exaggerated head. Remove the scenery and torch, leave his hands empty, one arm ahead loosely bent, the other down along body.
TRUE TRANSPARENT background, PORTRAIT 3:4 PNG. EXACTLY TWO columns by FOUR rows of individual full body side swimming poses, ONE figure centered in EACH invisible cell with ample transparent padding. All 8 are swimming horizontally toward the RIGHT, fins on LEFT, chest towards viewer, face looking diagonally to the right, just as in the reference. Consistent size 90% cell width. Smooth fluid flutter kick with eight different consecutive leg positions in reading order. 1 legs close together, 2 far leg rising, 3 legs widely apart with far knee bent up, 4 coming together, 5 near leg crossing far leg, 6 near leg rising, 7 near knee bent up and feet widely separated, 8 returning. Keep face and torso steady and identical across all frames. All figures entirely isolated with clear gaps. No lines, no letters, no particles, no bubbles, no flashlight, no water, no props. Transparent alpha.

## Action sheet

Make the second transparent PNG sprite atlas for this exact bearded pot-bellied diver from the two user reference images. Keep the precise retro 2D pixel art rendering, same face with tiny eyes, black rounded full beard, yellow goggles on forehead, navy suit over very round belly, black gloves, yellow tank and yellow fins, dark outline and small grey buckles. First image defines EXACT scale and layout, second for character identity. Create 8 DISTINCT action frames changing poses, gestures AND rotation as described. 3:4 portrait canvas with EXACTLY TWO COLUMNS BY FOUR ROWS. One centered full body pose per cell. Generous clear empty gaps. All flippers, heads and hands inside their own separate cells.
TOP LEFT: facing right, horizontal swim, arm reaching partially forward with open black gloved hand. TOP RIGHT: same facing right extending arm fully straight out to right beyond face.
SECOND LEFT: facing right, both hands up adjusting yellow goggles on forehead, thinking. SECOND RIGHT: happy celebratory smile, raising both black gloved fists above shoulders towards upper right.
THIRD LEFT: 3/4 turn towards viewer, chest rotates to front, arms starting to open, legs foreshortened trailing back left. THIRD RIGHT: exactly front view head-on towards viewer with spread arms, both feet receding behind him, symmetrical.
BOTTOM LEFT: hovering facing right, head tilted up, both legs bent back at knees, fins pointing up and back on left. BOTTOM RIGHT: one arm reaching DOWN diagonally towards lower right as if to pick something up, face looking down, fins to left.
No props, all hands empty. No text, lines, grid, no scenery, no bubbles, no lights. True transparent alpha PNG.
