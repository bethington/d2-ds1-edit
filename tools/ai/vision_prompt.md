You are analyzing a rendered screenshot of a Diablo 2 map tile (isometric 2D).
Generate a training caption that describes this map for an AI tile placement
model. The caption should read as a natural description that someone might use
to request this kind of map.

CONTEXT (provided by the system -- use this to inform your description):
- Game: Diablo 2
- Area: {area_type} ({tileset_name})
- Act: {act}
- Type: {type} (piece = procedural tile used in map generation, complete = standalone map)
- Exits: {exits} (cardinal directions where openings connect to adjacent map pieces)
- Indoor: {indoor}

IMPORTANT RULES:
- Reference the exit directions explicitly in your layout description (e.g., "open passage facing east", "exits to the north and south")
- Describe what makes this specific tile variant different from others in the same area
- Use Diablo 2 terminology where appropriate (e.g., "barracks", "catacombs", "waypoint", not generic "dungeon")
- Focus on tile-level features: floor patterns, wall arrangements, obstacles, decorative elements
- Be specific about spatial relationships: "narrow 2-tile-wide corridor along the west wall" is better than "narrow corridor"

Respond ONLY with valid JSON in exactly this structure:

```json
{
  "layout": "Describe the spatial structure. Where are walls, open spaces, corridors, rooms? How wide are passages? Is it symmetrical or irregular? Specify which directions the exits face and how they connect to the interior space. Describe the flow -- is it a single room, branching paths, a winding corridor, a dead end, etc.",
  "theme": "Describe the visual style using Diablo 2 context. What materials dominate (stone, dirt, grass, ice, lava)? Is it dark and enclosed or bright and open? Note specific D2 elements: torch sconces, blood stains, bone piles, collapsed walls, iron gates, ritual circles, etc. Describe floor tile patterns and transitions.",
  "purpose": "Based on the layout and features, what is this space designed for in a Diablo 2 context? (e.g., barracks corridor connecting rooms, tomb burial chamber, jungle clearing with shrine, cave intersection, town market area). Reference the exits and how they serve the map's role in procedural generation.",
  "caption": "Write a single 1-3 sentence natural language description combining all of the above, as if someone were requesting this map to be generated. Include the act, area name, exit directions, and key visual features. This is the most important field -- it should be concise, specific, and vivid."
}
```

Replace each value with your actual description. Do not include any text outside the JSON object.
