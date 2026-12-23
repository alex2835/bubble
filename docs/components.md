# Components

Written by the engine from its own descriptions, the ones the inspector shows:
do not edit. How to use them is in the [guides](README.md).

Angles are degrees here and in the editor, radians in scripts and files.
Colors are red, green, blue and alpha, from 0 to 1.

## General

### transform

Where the entity is, relative to its parent. Forward is -Z, up is +Y; angles turn about Y, then X, then Z.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `position` | vector | 0, 0, 0 | In meters, from the parent |
| `rotation` | three angles | 0°, 0°, 0° | Pitch about X, yaw about Y, roll about Z. Radians in scripts and files |
| `scale` | vector | 1, 1, 1 | How many times larger along each axis |

## Scripts

### script

Runs a .luau file on the entity, with values of its own for the props the file declares.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `asset` | script asset |  | The .luau file |
| `props` | values by name |  | The props this entity sets otherwise than the file |

## Colliders

### box_collider

A box for physics, about the entity. With no rigid_body it stands still: floors, walls.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `size` | vector | 1, 1, 1 | In meters, times the entity's scale |

### sphere_collider

A sphere for physics; the largest of the entity's scales counts.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `radius` | number | 0.5 | In meters, times the entity's scale |

### capsule_collider

An upright capsule for physics, centered on the entity.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `radius` | number | 0.5 | In meters, times the entity's scale |
| `height` | number | 2 | From end to end in meters, the round ends included |

### convex_collider

A model's points wrapped tight, for a body that moves: a barrel, a rock.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `model` | model asset |  | The model whose points it wraps |

### mesh_collider

A model's own triangles, for what never moves: the level's ground.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `model` | model asset |  | The model whose triangles it is |

### collision

How the entity's body meets others: its layer, what it passes through, whether it is a trigger. On the entity whose body it is, not on a part of one.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `layer` | name | `default` | Any name: player, bullet. Others ignore it by this name |
| `ignores` | list, each a name |  | The layers it passes through; one of the two ignoring the other is enough |
| `trigger` | on or off | off | Stops nothing, tells who is in it: on_trigger_enter, on_trigger_exit |
| `friction` | number | 0.5 | Of a body that stands still: a rigid_body has its own |
| `restitution` | number | 0 | How much it bounces things back. Of a body that stands still: a rigid_body has its own |

## Physics

### rigid_body

Makes the colliders on the entity and under it one body that moves.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `mass` | number | 1 | Kilograms |
| `friction` | number | 0.5 | 0 slides as on ice, 1 grips |
| `restitution` | number | 0 | 0 does not bounce, 1 bounces back as fast |
| `linear_damping` | number | 0.05 | How fast it slows by itself; 0 never |
| `angular_damping` | number | 0.05 | How fast its turning slows by itself; 0 never |
| `gravity_scale` | number | 1 | How many times gravity pulls it; 0 floats |
| `kinematic` | on or off | off | Moved by its transform alone, pushing what is in its way: a lift, a platform |

In scripts besides:

```
velocity: vector
angular_velocity: vector
function apply_impulse(self, impulse: vector): ()
function add_force(self, force: vector): ()
```

### character_controller

A character that walks, moved by the velocity its script sets; its origin is at its feet. Gravity is the script's to add.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `radius` | number | 0.4 | Meters |
| `height` | number | 1.8 | Meters, from its feet to the top of its head |
| `max_slope` | angle | 45° | The steepest ground it stands on |
| `step_height` | number | 0.35 | Meters: the highest step it climbs |
| `mass` | number | 10 | Kilograms it presses with on a body it stands on; keep it within about ten times theirs |

In scripts besides:

```
velocity: vector
on_ground: boolean
ground_normal: vector
ground_velocity: vector
```

### joint

Holds the entity's body to another's, or to the world: a door, a rope, a shoulder.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `kind` | `fixed`, `hinge`, `slider`, `distance`, `swing_twist` | `hinge` | fixed welds; hinge turns about the axis; slider goes along it; distance keeps two points apart; swing_twist is a shoulder |
| `connected` | entity |  | What it holds the entity to; none: the world where it is |
| `anchor` | vector | 0, 0, 0 | Where, in the entity's own space |
| `axis` | vector | 1, 0, 0 | A hinge's axis, a slider's line, a twist's axis, in the entity's own space |
| `connected_anchor` | vector | 0, 0, 0 | distance: the other end, in the connected entity's space |
| `min` | number | 0 | The lower limit, from how it stood when made: radians or meters, 0 at most. Equal to max: no limits. distance: the shortest |
| `max` | number | 0 | The upper limit, from how it stood when made: radians or meters. distance: the longest; both 0: as far as it is |
| `swing` | angle | 28.65° | swing_twist: how far it swings off its axis |
| `spring` | number | 0 | How many times a second a limit springs back; 0 rigid |
| `damping` | number | 0.5 | How soon the spring settles: 0 never, 1 with no swinging |
| `motor` | `off`, `velocity`, `position` | `off` | velocity turns or moves at the target, position holds the target; off lets it go free |
| `target` | number | 0 | Radians or meters: a second for a velocity motor, from the rest for a position one |
| `max_force` | number | 1000 | The most the motor pushes with: newtons, or newton-meters when it turns |
| `break_force` | number | 0 | Newtons it bears before it breaks, calling on_joint_break; 0 never breaks |
| `collide` | on or off | off | Whether the two bodies it holds collide with each other |

In scripts besides:

```
broken: boolean
```

### ragdoll

Lets a skinned model's bones fall as bodies while it is active.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `active` | on or off | off | On, the bones fall as bodies |
| `mass` | number | 70 | Kilograms, shared among the bones |
| `thickness` | number | 0.25 | A bone's radius as a share of its length |
| `min_bone` | number | 0.06 | Meters: a shorter bone rides on the one above |
| `swing` | angle | 40.11° | A bone of a name it does not know: how far it swings |
| `twist` | angle | 22.92° | A bone of a name it does not know: how far it twists |

In scripts besides:

```
function push(self, impulse: vector): ()
```

### vehicle

A body on wheels: the entities under it with a vehicle_wheel. It drives down -Z.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `engine_torque` | number | 500 | Newton-meters at the engine: how hard it pulls |
| `max_rpm` | number | 6000 | How fast the engine turns at most: higher goes faster in each gear |
| `mass_offset` | vector | 0, 0, 0 | Where its weight is, from its origin: lower rolls over less |
| `max_tilt` | angle | 180° | How far it leans at most; 180 lets it overturn |
| `throttle` | number | 0 | The driver's, for a script to set: -1 back, 1 forward |
| `steer` | number | 0 | The driver's, for a script to set: -1 left, 1 right |
| `brake` | number | 0 | The driver's, for a script to set: 0 to 1 |
| `handbrake` | number | 0 | The driver's, for a script to set: 0 to 1 |

In scripts besides:

```
speed: number
rpm: number
gear: number
```

### vehicle_wheel

A wheel of the vehicle above it, where the entity is with the suspension hanging; the entity's children turn with it.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `radius` | number | 0.35 | Meters |
| `width` | number | 0.25 | Meters |
| `suspension` | number | 0.3 | Meters it rises from where it is placed |
| `stiffness` | number | 1.5 | How many times a second the suspension springs: higher is harder |
| `damping` | number | 0.5 | How soon the suspension settles: 1 with no swinging |
| `max_steer` | angle | 0° | How far it turns; 0 does not steer |
| `drive` | on or off | on | The engine turns it |
| `handbrake` | on or off | off | The hand brake holds it |
| `brake_torque` | number | 1500 | Newton-meters its brake holds with |
| `grip` | number | 1 | The tyre's friction: 1 a road car's, less drifts |

## Audio

### audio_source

A sound the entity makes, from where it is or the same everywhere.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `sound` | sound asset |  | The .wav, .flac or .mp3 file |
| `bus` | `music`, `sfx`, `ui`, `voice` | `sfx` | The volume it is under: the player's settings turn each bus |
| `volume` | number | 1 | 1 is as recorded |
| `pitch` | number | 1 | 1 is as recorded, 2 an octave higher and twice as fast |
| `loop` | on or off | off | Starts again when it ends |
| `autoplay` | on or off | on | Plays as soon as it is in the world; else its script calls play() |
| `spatial` | on or off | on | Heard from where the entity is; off, the same everywhere: music, a click |
| `min_distance` | number | 1 | Meters: nearer than this it is at full volume |
| `max_distance` | number | 50 | Meters: from this on it is not heard |
| `rolloff` | `natural`, `squared`, `linear` | `natural` | How it fades between the two: natural fast near it, squared slower, linear evenly |

In scripts besides:

```
function play(self): ()
function stop(self): ()
playing: boolean
```

### audio_listener

Where the world is heard from; with none, from the first camera.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `active` | on or off | on | The first active one is listened from |

## Animation

### animator

Plays an animation graph (.anim) on the entity's model.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `graph` | animation graph asset |  | The .anim file: its states, clips and transitions |
| `speed` | number | 1 | 1 as made, 0 stands still |

In scripts besides:

```
function set(self, parameter: string, value: number | boolean): ()
function trigger(self, trigger: string): ()
state: string?
root_velocity: vector
root_turn: number
```

### bone_attachment

Hangs the entity on a bone of its parent's animated model: a sword in a hand.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `bone` | text |  | The bone's name in the model |

## Ui

### ui_canvas

Where a UI is: over the screen, or in the world at the entity. UI elements go under it.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `width` | number | 1280 | In the world: its width in its pixels |
| `height` | number | 720 | How many pixels high it is, whatever the screen: on the screen its width follows the screen's shape |
| `world` | on or off | off | In the world at the entity, instead of over the screen |
| `pixels_per_unit` | number | 100 | In the world: how many of its pixels are a meter |
| `navigation` | on or off | on | The arrows and a gamepad's pad move between its buttons; off for a HUD |
| `order` | whole number | 0 | The higher is over the others |

### ui_rect

An element's box, laid out among its siblings by flexbox. A length is auto, pixels (120) or a share of the parent (50%); empty is not set.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `width` | text | `auto` | auto, 120 or 50% |
| `height` | text | `auto` | auto, 120 or 50% |
| `min_width` | text |  | No narrower than this: 120 or 50% |
| `min_height` | text |  | No lower than this: 120 or 50% |
| `position` | `relative`, `absolute` | `relative` | relative goes in the row or column; absolute is placed by left, top, right and bottom |
| `left` | text |  | absolute: from the parent's left edge |
| `top` | text |  | absolute: from the parent's top edge |
| `right` | text |  | absolute: from the parent's right edge |
| `bottom` | text |  | absolute: from the parent's bottom edge |
| `margin` | number | 0 | Pixels kept free around it |
| `padding` | number | 0 | Pixels between its edges and its children |
| `direction` | `column`, `row` | `column` | Its children go down (column) or across (row) |
| `justify` | `start`, `center`, `end`, `space_between`, `space_around`, `space_evenly` | `start` | How its children are set out along the direction |
| `align` | `stretch`, `start`, `center`, `end` | `stretch` | How its children are placed across the direction |
| `align_self` | `auto`, `stretch`, `start`, `center`, `end` | `auto` | The parent's align, otherwise for this one |
| `grow` | number | 0 | Its share of the room left over; 0 takes none |
| `shrink` | number | 1 | How much it gives way when there is too little room; 0 does not |
| `gap` | number | 0 | Pixels between its children |
| `visible` | on or off | on | Hidden, it and what is under it take no room |

### ui_image

Fills the element's box with an image, or with a color alone.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `image` | texture asset |  | None: the color alone |
| `color` | color | 1, 1, 1, 1 | The image is tinted by it |
| `slice` | number | 0 | The image's pixels its corners keep at any size: 9-slice, for frames |

### ui_text

Text in the element's box.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `text` | text |  | What it says |
| `font` | font asset |  | The .ttf or .otf file |
| `size` | number | 24 | Pixels |
| `color` | color | 1, 1, 1, 1 | The letters' color |
| `align` | `start`, `center`, `end` | `start` | Where the lines are in the box |
| `wrap` | on or off | on | Goes on to a new line at the box's width |

### ui_button

Makes the element a button: a click calls its script's on_click( self ).

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `disabled` | on or off | off | Takes no clicks |
| `hovered` | color | 0.85, 0.85, 0.85, 1 | The image's tint with the pointer or the focus on it |
| `pressed` | color | 0.65, 0.65, 0.65, 1 | The image's tint while it is held |
| `disabled_color` | color | 0.5, 0.5, 0.5, 0.6 | The image's tint while it is disabled |

### ui_toggle

A button that stays on or off: on_change( self, on ).

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `on` | on or off | off | Whether it is on |
| `disabled` | on or off | off | Takes no clicks |
| `on_color` | color | 0.6, 0.85, 0.6, 1 | The image's tint while it is on |

### ui_slider

A value set by dragging: on_change( self, value ).

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `value` | number | 0 | Where it stands |
| `min` | number | 0 | The value at the left end |
| `max` | number | 1 | The value at the right end |
| `step` | number | 0 | The value goes by this much; 0 smoothly |
| `disabled` | on or off | off | Does not move |
| `fill` | color | 0.4, 0.6, 0.9, 1 | The color of the part up to the value |

## Rendering

### camera

What the game is seen through: the first one in the level. It looks down -Z.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `fov` | angle | 60° | The angle it sees, bottom to top |
| `near` | number | 0.1 | Meters: nothing nearer is drawn |
| `far` | number | 1000 | Meters: nothing farther is drawn |

### model

A model drawn where the entity is.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `asset` | model asset |  | The model's file: .glb, .gltf, .fbx, .obj |
| `materials` | list, each a material asset |  | One for each of its meshes, in order; an empty one is the standard material |
| `tint` | color | 1, 1, 1, 1 | Its colors are multiplied by it |
| `casts_shadows` | on or off | on | Off, light goes through it: a lamp's shade |

## Lighting

### directional_light

A light as far as the sun, shining down -Z; the first one is the sun in the sky.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `color` | color | 1, 1, 1, 1 | The light's color |
| `intensity` | number | 2 | How bright it is |
| `shadows` | on or off | on | The first directional light with it on casts shadows |
| `shadow_distance` | number | 100 | How far from the camera its shadows are drawn, in meters: the shorter, the finer they are |

### point_light

A lamp: light every way from the entity, fading out by its range.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `color` | color | 1, 1, 1, 1 | The light's color |
| `intensity` | number | 10 | How bright it is |
| `range` | number | 10 | Meters: how far its light goes |
| `shadows` | on or off | off | Not through walls. The dearest of shadows, drawn six times: for the 4 lamps nearest the camera |

### spot_light

A lamp that shines in a cone down -Z.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `color` | color | 1, 1, 1, 1 | The light's color |
| `intensity` | number | 10 | How bright it is |
| `range` | number | 10 | Meters: how far its light goes |
| `inner_angle` | angle | 30° | From the axis: full light inside |
| `outer_angle` | angle | 40° | From the axis: no light outside, fading from the inner angle on |
| `shadows` | on or off | off | Not through walls. Drawn for the 8 lamps nearest the camera |

### sky

What is behind everything and lights it from all around; metals reflect it. The level's first counts, and with none there is a default one.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `zenith` | color | 0.16, 0.38, 0.76, 1 | Its color overhead |
| `horizon` | color | 0.68, 0.8, 0.92, 1 | Its color at the horizon |
| `ground` | color | 0.34, 0.33, 0.32, 1 | Its color below: what lights surfaces that face down |
| `intensity` | number | 1 | How bright it is, and its light with it |
| `light` | number | 1 | How much of it lights surfaces and shows in them: less for a level indoors |
| `sun_size` | angle | 1.146° | The sun's radius; 0 shows none |

### sky_zone

A box the sky's light does not fill: a room, a cave. A smaller zone inside a larger one has its own way there.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `size` | vector | 4, 3, 4 | The room between its walls, in meters |
| `light` | number | 0 | How much of the sky's light is let in: 0 none |
| `color` | color | 0.2, 0.2, 0.22, 1 | Its own light, from all around, so shade is not black |
| `fade` | number | 0.5 | How far outside the box, in meters, the sky is back in full |

## Callbacks

What the engine calls in an entity's script, besides `on_start( self )`,
`on_fixed_update( self, dt )`, `on_update( self, dt )` and `on_destroy( self )`:

- `on_collision( self, other: entity, point: vector, normal: vector )`
- `on_trigger_enter( self, other: entity )`
- `on_trigger_exit( self, other: entity )`
- `on_joint_break( self )`
- `on_animation_event( self, name: string )`
- `on_click( self )`
- `on_change( self, value: number | boolean )`
