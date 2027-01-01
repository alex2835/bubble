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

## Network

### networked

The same entity on every machine that plays the level: moved by its owner's, shown by the others.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `owner` | whole number | 0 | The player whose machine moves it and writes its script's owned values; 0: the server's. The server sets it |

In scripts besides:

```
mine: boolean
velocity: vector
```

## Scripts

### script

Runs a .luau file on the entity, with values of its own for the props the file declares.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `asset` | script asset |  | The .luau file |
| `props` | values by name |  | The props this entity sets otherwise than the file |

## Navigation

### navmesh

A box where characters find their way: the ground in it is found from the colliders that stand still. Select it to see it.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `size` | vector | 50, 10, 50 | The box in meters, about the entity, times its scale; along the world's axes however it is turned |
| `radius` | number | 0.4 | Of whom it is for, in meters: how far from walls they keep |
| `height` | number | 1.8 | Of whom it is for, in meters: the lowest ceiling they go under |
| `max_slope` | angle | 45° | The steepest ground they climb |
| `step_height` | number | 0.35 | The highest step they climb, in meters |
| `cell` | number | 0.2 | The side of the squares the ground is looked over by, in meters. Smaller finds narrower ways and takes longer; half the radius does |
| `ignores` | list, each a name |  | Layers whose colliders are not there for it: collision.layer |

### nav_agent

Goes where a script tells it - nav_agent:go_to( point ) - over a navmesh, round walls and others. Walks by the entity's character_controller if it has one, else moves the entity.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `speed` | number | 3.5 | Meters a second |
| `acceleration` | number | 12 | Meters a second, each second: how soon it is at its speed |
| `turn_speed` | angle | 540° | Degrees a second it turns the way it goes, radians in scripts; 0 does not |
| `radius` | number | 0.4 | Its own size, in meters: how far others go round it |
| `stop_distance` | number | 0.1 | How far from its target it has arrived, in meters |
| `avoid` | on or off | on | Goes round other agents and characters |
| `move` | on or off | on | Off, it only says where to: a script moves it by nav_agent.velocity |

In scripts besides:

```
moving: boolean
remaining: number
velocity: vector
function go_to(self, target: vector): ()
function stop(self): ()
```

### nav_obstacle

On a rigid_body: agents go round it while it lies still - a door, a crate - and through where it was once it is gone.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `rest` | number | 0.25 | Seconds it lies still before it is in the way |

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
| `buoyancy` | number | 1.6 | How a `water` bears it when it is all under, in shares of its weight: 1 hangs where it is, 1.6 floats like wood, 0 sinks |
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
| `kinematic` | on or off | off | Moved by its transform, through anything, instead of by its velocity; it still knows the ground |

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
| `stiffness` | number | 0 | How hard the joints pull back to the pose it fell from: 0 limp, 1 as a man holds himself. Let down over time, the body settles |

In scripts besides:

```
function push(self, impulse: vector, point: vector?): ()
position: vector
velocity: vector
facing_up: boolean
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
| `echo` | number | 1 | Its share of the room's echo: 0 none. One that is not spatial has none anyway |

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

### acoustics

What the air and the walls of a level do to its sounds; the first one counts. The echo is that of the place the listener is in, and walls muffle: both found by the colliders.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `echo` | number | 1 | How loud the place answers: 0 not at all |
| `walls` | `concrete`, `metal`, `wood`, `plaster`, `furnished`, `soft`, `cave` | `concrete` | What the walls are of, where no zone says |
| `muffle` | number | 1 | How much a wall in the way takes of a sound: 0 nothing |
| `air` | number | 1 | How much of its high a far sound loses: 0 nothing, 1 as in air, 5 kHz left from 100 meters |
| `speed_of_sound` | number | 343 | Meters a second: a far shot is seen before it is heard. 0 and it is heard at once |

### echo_zone

A box with an echo of its own, whatever is found by the colliders: a room, a cave. A smaller zone inside a larger one has its own.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `size` | vector | 8, 3, 8 | The room between its walls, in meters: the larger, the longer it answers |
| `walls` | `concrete`, `metal`, `wood`, `plaster`, `furnished`, `soft`, `cave` | `concrete` | What the walls are of: the softer, the shorter and duller the echo |
| `seconds` | number | 0 | How long the echo dies away. 0: as long as such a room's does |
| `level` | number | 1 | How loud it is: 0 no echo at all |
| `fade` | number | 1 | How far outside the box, in meters, nothing is left of it |

## Animation

### animator

Plays an animation graph (.anim) on the entity's model.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `graph` | animation graph asset |  | The .anim file: its states, clips and transitions |
| `speed` | number | 1 | 1 as made, 0 stands still |
| `every_frame` | on or off | off | Posed each frame, though small on the screen or out of sight: where the game itself goes by its bones |

In scripts besides:

```
function set(self, parameter: string, value: number | boolean): ()
function trigger(self, trigger: string): ()
function layer_state(self, layer: string): string?
state: string?
root_velocity: vector
root_turn: number
```

### foot_ik

Beside an animator: sets the feet on slopes, steps and stones.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `weight` | number | 1 | 0 leaves the feet as the clips have them |
| `reach` | number | 0.4 | Meters over and under the entity that ground is looked for: about a character's step_height |
| `left` | text | `LeftFoot` | The left foot's bone |
| `right` | text | `RightFoot` | The right foot's bone |
| `ignores` | list, each a name |  | Collision layers that are no ground: its own body's |

### look_at

Beside an animator: turns the head to another entity, the neck and the back helping.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `target` | entity |  | What it looks at; empty: nothing |
| `offset` | vector | 0, 0, 0 | Meters from the target, in its own space: 0, 1.6, 0 for the eyes of one who stands; 0, 0, -20 of a camera to look where it looks |
| `weight` | number | 1 | 0 leaves the head as the clips have it |
| `head` | text | `Head` | The head's bone |
| `body` | number | 0.4 | The share of the turn the neck and the back take |
| `limit` | angle | 68.75° | How far it turns either way; well past it, it gives up |
| `time` | number | 0.15 | Seconds a turn takes, about |

### lean

Beside an animator: leans the body into a start, a stop, a turn.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `amount` | number | 1 | 1 as far as a body must to stay on its feet, 0 not at all |
| `limit` | angle | 11.46° | The most it leans |
| `time` | number | 0.15 | Seconds over which a change of speed is felt |

### flinch

Beside an animator: the body gives where a script's flinch:hit strikes it.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `amount` | number | 1 | 1 as a man of 70 kg gives, 0 not at all |
| `time` | number | 0.4 | Seconds till it is over, about |
| `limit` | angle | 34.38° | The most a joint turns |

In scripts besides:

```
function hit(self, point: vector, impulse: vector): ()
```

### limb_ik

On an entity under an animated one: pulls a hand or a foot of it here.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `bone` | text |  | The end of the limb, a bone of the model: LeftHand |
| `weight` | number | 1 | 0 leaves the limb as the clips have it |
| `turn` | on or off | off | The hand turned as this entity is, too, from how it is in the model at rest |

### spring_bones

On a skinned model: bones that swing after the rest - a cloak, a tail, hair.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `bones` | list, each a text |  | The first bone of each chain: all under it swings |
| `stiffness` | number | 0.15 | 0 hangs loose, 1 keeps its shape |
| `damping` | number | 0.25 | 0 swings on and on, 1 stops at once |
| `gravity` | number | 1 | The share of the world's; 0 for none |
| `wind` | number | 1 | How much the level's wind takes it |
| `limit` | angle | 68.75° | How far a bone bends from the one it hangs from |
| `radius` | number | 0.03 | Meters it keeps from the body: half the cloth's thickness |
| `collides` | on or off | on | Kept out of the body it hangs on, and of the ground under it |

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
| `key` | text |  | The key of a text in the project's .lang files, said instead of text in the player's language |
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

### ui_input

A line the player types, kept in the ui_text beside it: on_change( self, text ), and on_submit( self, text ) at Enter.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `placeholder` | text |  | Said, paler, while nothing is typed |
| `most_letters` | whole number | 32 | How many letters it takes |
| `disabled` | on or off | off | Takes no text |
| `caret` | color | 1, 1, 1, 1 | The color of where the next letter goes |

## Rendering

### terrain

Ground made of heights, shaped in the editor with brushes: hills, a valley, banks. It is walked on and collided with as it is - no collider -, and a navmesh, grass and scatters lie on it.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `asset` | terrain asset |  | The .terrain with its heights and what covers it |
| `layers` | list, each a material asset |  | Up to four materials it is painted with, the first under all the rest: their color, color map, normal map and roughness |
| `tile` | number | 4 | Meters a layer's image goes across before it repeats |
| `casts_shadows` | on or off | on | Its hills shade the ground behind them |

### scatter

Models strewn over the ground - a wood, stones, flowers -, thousands of them without an entity each. The ground is the entity's own model or terrain or, with none, the nearest parent's: give a field a child for each kind.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `models` | list, each a model asset |  | Each place takes one of these |
| `density` | number | 2 | How many on a hundred square meters: 1 - 3 is a wood, 50 flowers |
| `min_scale` | number | 0.8 | The smallest's size, 1 as its model |
| `max_scale` | number | 1.2 | The largest's size, 1 as its model |
| `patches` | number | 0 | 0 evenly all over, 1 in groves with nothing between |
| `patch_size` | number | 20 | Meters across a grove, about |
| `max_slope` | angle | 35° | None stand on steeper ground |
| `lean` | number | 0 | 0 upright, as trees grow; 1 square to the ground, as stones lie |
| `sink` | number | 0 | Meters into the ground: no gap under a tree on a slope |
| `seed` | whole number | 1 | Another number places them otherwise |
| `distance` | number | 200 | Meters from the camera they are seen to |
| `casts_shadows` | on or off | on | Off for the small and many: grass, flowers |
| `impostors` | on or off | on | Far off, a heavy model is a picture of itself: much cheaper. Off for one that glows or shines, which a picture does not |
| `trunk` | number | 0 | The radius in meters of what nobody walks through, as high as the model; 0 lets them |
| `layer` | whole number | 0 | On a terrain, only where this layer of it is painted, from 1; 0 all over |

### camera

What the game is seen through: the first one in the level. It looks down -Z.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `fov` | angle | 60° | The angle it sees, bottom to top |
| `near` | number | 0.1 | Meters: nothing nearer is drawn |
| `far` | number | 1000 | Meters: nothing farther is drawn |

### post_process

What the picture goes through before the screen: exposure, the glow of bright things, colors. The level's first counts, and with none the picture is as it was drawn.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `exposure` | number | 0 | In stops: 1 is twice as bright, -1 half as bright |
| `bloom` | number | 0.3 | How strong the glow around bright things is; 0 none, which is cheaper |
| `bloom_threshold` | number | 1 | How bright a thing glows from: 1 is a white wall in full light, 0 makes everything glow |
| `contrast` | number | 1 | 1 as it is; more, light is lighter and dark is darker |
| `saturation` | number | 1 | 1 as it is, 0 black and white |
| `vignette` | number | 0 | How dark the picture's corners are; 0 not at all |
| `ambient_occlusion` | number | 1 | Soft shade in corners, in creases and under things, where less of the sky's light gets: 1 as it is, more is darker, 0 none, which is cheaper |
| `ambient_occlusion_radius` | number | 1 | How near things shade each other so, in meters: 1 for rooms and people, more for a wide landscape |

### particles

Small pictures born at the entity and gone in a moment: smoke, sparks, fire, dust. They fly along its +Y and touch nothing.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `playing` | on or off | on | New ones are born; turned off, those there live on, and turned on again it begins anew |
| `rate` | number | 20 | How many a second |
| `burst` | whole number | 0 | How many at once as it begins: a blast |
| `duration` | number | 0 | For how many seconds they are born; 0 for ever. In the editor it begins again when all are gone |
| `most` | whole number | 500 | Never more than this at a time |
| `lifetime` | number | 1.5 | How many seconds one lives |
| `lifetime_spread` | number | 0.3 | How much one's lifetime differs: a share of it, more or less |
| `shape` | `point`, `box`, `sphere`, `ring` | `point` | Where they are born: at the entity, anywhere in a box or a sphere, or along the edge of a ring across its Y |
| `shape_size` | vector | 1, 1, 1 | The box's, the sphere's or the ring's size across, in meters |
| `spread` | angle | 20.05° | How far from the entity's +Y they fly: 0 a jet, 180 every way |
| `speed` | number | 2 | How fast they are born, in meters a second |
| `speed_spread` | number | 0.3 | How much one's speed differs: a share of it, more or less |
| `acceleration` | vector | 0, 0, 0 | Meters a second, each second, in the world: 0, -9.8, 0 falls, 0, 1, 0 rises like smoke |
| `drag` | number | 0 | How quickly the air stops them: 1 leaves a third of the speed after a second |
| `turbulence` | number | 0 | Whirls of the air carry them, about this many meters a second: 0.3 for smoke, 1 for fire, more for a storm |
| `turbulence_size` | number | 1 | How big those whirls are, in meters |
| `wind` | number | 0 | The share of the level's `wind` that carries them: 1 for smoke and leaves, 0.3 for rain, 0 for none |
| `swirl` | angle | 0° | How far they go round the entity's Y in a second: a tornado, a portal; below 0 the other way |
| `pull` | number | 0 | Meters a second toward the entity, where they stop; below 0 away from it: a blast's ring |
| `follow` | on or off | off | They move with the entity; off, it leaves them behind as a trail |
| `texture` | texture asset |  | The picture; none is a soft round spot |
| `columns` | whole number | 1 | Pictures across, when the texture is a sheet of several |
| `rows` | whole number | 1 | Pictures down the sheet |
| `pictures` | `played`, `random` | `played` | What the sheet's pictures are for: played through a life, one melting into the next, or a random one for each particle |
| `size_start` | number | 0.2 | Meters across when born |
| `size_end` | number | 0.4 | Meters across at the end of a life |
| `size_spread` | number | 0 | How much one's size differs: a share of it, more or less |
| `color_start` | color | 1, 1, 1, 1 | When born; the picture is multiplied by it |
| `color_end` | color | 1, 1, 1, 0 | At the end of a life: with no opacity, one fades out |
| `middle` | number | 0 | The share of a life at which it has size_middle and color_middle, on the way from the start to the end; 0 goes straight |
| `size_middle` | number | 0.3 | Meters across at the middle, if any |
| `color_middle` | color | 1, 1, 1, 1 | At the middle, if any |
| `fade_in` | number | 0.1 | The share of a life one appears in; 0 at once |
| `intensity` | number | 1 | How bright: over 1 it glows, with post_process.bloom |
| `spin` | angle | 0° | How fast one turns at most, a second, either way; 0 keeps them upright |
| `facing` | `eye`, `flat`, `tumble` | `eye` | Which way it is turned: to the eye; flat across the entity's Y, as a ring on water; or tumble - every way in turn, by its spin -, as a leaf |
| `stretch` | number | 0 | Drawn out along its flight by this many seconds of it: 0.05 makes streaks of sparks |
| `softness` | number | 0 | It fades this many meters before what it goes into - the ground, a wall -; 0 is cut off by it with a sharp edge, and cheaper |
| `glow` | on or off | off | Adds its light to what is behind instead of hiding it: fire, sparks |
| `lit` | on or off | off | The world's lights and shadows fall on it: smoke, dust. Off, it is as bright anywhere, and cheaper |

In scripts besides:

```
function emit(self, count: number): ()
count: number
```

### model

A model drawn where the entity is.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `asset` | model asset |  | The model's file: .glb, .gltf, .fbx, .obj |
| `materials` | list, each a material asset |  | One for each of its meshes, in order; an empty one is the model's own, or the standard material |
| `tint` | color | 1, 1, 1, 1 | Its colors are multiplied by it |
| `casts_shadows` | on or off | on | Off, light goes through it: a lamp's shade |
| `takes_decals` | on or off | on | Off, decals do not lie on it: a cart that rolls over a marking. A model with a skeleton takes only those hung on its bones |

In scripts besides:

```
function raycast(self, from: vector, to: vector): { point: vector, normal: vector, distance: number, bone: string?, on_bone: vector, on_bone_normal: vector }?
```

### decal

A material laid over the models in a box, looking down the entity's -Z: a stain, a road's marking, a bullet's hole. Turned by -90° about X, it lies on the ground. With a bone_attachment, a child of a model with a skeleton, it lies on that model alone and bends with its skin: a wound, mud, a tattoo.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `material` | material asset |  | What is laid: its base_color_map's transparent parts leave the surface as it is, a normal_map and emission count too |
| `size` | vector | 1, 1, 0.5 | Its box in meters: across, up, and how deep it reaches, half before the entity and half behind |
| `tint` | color | 1, 1, 1, 1 | Its colors are multiplied by it; its opacity fades it |
| `angle` | angle | 70° | A surface turned from it by more has none of it: keeps it off the sides of what it lies on |
| `order` | whole number | 0 | Of two in one place, the greater lies over the other |
| `custom` | vector | 0, 0, 0 | Three numbers its material's own WGSL reads as in.custom: how far a stain has spread, how dry it is. The standard material has no use for them |

### grass

Grass over the entity's own model, whatever its shape: a field, hills. Drawn by the GPU alone, with no model of its own; the level's wind moves it.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `density` | number | 250 | Blades on a square meter near the camera; farther there are fewer, and wider |
| `height` | number | 0.6 | A blade's, in meters |
| `width` | number | 0.025 | A blade's, in meters |
| `color` | color | 0.52, 0.66, 0.24, 1 | At the tips |
| `root_color` | color | 0.14, 0.24, 0.08, 1 | At the ground: near the ground's own color looks natural |
| `variation` | number | 1 | How unlike each other the blades are: 0 a lawn, 1 a meadow with patches |
| `distance` | number | 120 | Meters from the camera it is seen to |
| `max_slope` | angle | 50° | It does not grow on steeper ground |
| `layer` | whole number | 0 | On a terrain, only where this layer of it is painted, from 1; 0 all over |

### wind

The level's wind: it blows along the ground down the entity's -Z, in waves of gusts, and moves the grass. The level's first counts.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `strength` | number | 0.5 | How far it lays the grass: 0.2 a breeze, 1 a strong wind |
| `speed` | number | 7 | Meters a second the gusts run at |
| `gusts` | number | 0.75 | The share of it that comes in waves; the rest blows all the time |
| `gust_size` | number | 14 | Meters from one wave to the next |

### water

A lake or a pool: a flat surface across its entity's X and Z. It shows what is under it, mirrors what stands over it and ripples in the level's `wind`. A `rigid_body` floats in it by its `buoyancy`, a script asks where it is: `water.surface( at )`.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `width` | number | 20 | Meters along its X |
| `length` | number | 20 | Meters along its Z |
| `color` | color | 0.09, 0.3, 0.32, 1 | What its depths look like where the bottom is not seen |
| `clarity` | number | 5 | Meters of it through which next to nothing is seen: a forest lake 3, a pool 20 |
| `waves` | number | 0.5 | How rough its ripples are: 0 a mirror, 1 a breeze; a gust of the level's `wind` makes them rougher where it passes |
| `wave_size` | number | 2.5 | Meters from one ripple to the next, the largest |
| `foam` | number | 0.25 | How deep the water is, in meters, where the foam along its shore ends; 0, no foam |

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
| `fog_share` | number | 1 | How much of its light shows in fog with lamp_glow: 0 for a lamp that only helps to see |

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
| `fog_share` | number | 1 | How much of its light shows in fog with lamp_glow: 0 for a lamp that only helps to see |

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
| `atmosphere` | on or off | off | The sky's color worked out from the height of the first directional light: day, sunset, night. In place of zenith and horizon; the light itself reddens too |
| `haze` | number | 1 | Atmosphere: dust in the air. 0 none, 1 a clear day, 5 a hazy one with a wide glow around the sun |
| `night` | color | 0.05, 0.07, 0.14, 1 | Atmosphere: its color with the sun gone |

### sky_zone

A box the sky's light does not fill: a room, a cave. A smaller zone inside a larger one has its own way there. Fog in it has as much light as it lets in.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `size` | vector | 4, 3, 4 | The room between its walls, in meters |
| `light` | number | 0 | How much of the sky's light is let in: 0 none |
| `color` | color | 0.2, 0.2, 0.22, 1 | Its own light, from all around, so shade is not black |
| `fade` | number | 0.5 | How far outside the box, in meters, the sky is back in full |

### fog

Fog over the whole level: what is far takes its color. The level's first counts.

| Field | Type | Default | What it is |
| --- | --- | --- | --- |
| `color` | color | 0.68, 0.76, 0.84, 1 | What is far away turns into it; near the sky's horizon looks natural |
| `density` | number | 0.02 | How much a meter of it hides: 0.01 leaves a third of what is 100 meters away, 0.1 of what is 10 away |
| `height` | number | 0 | Up to this height, in meters along Y, it is as thick as density says; thinner over it |
| `falloff` | number | 0.1 | How quickly it thins over its height, a share a meter; 0 is as thick everywhere |
| `start` | number | 0 | Meters from the camera that stay clear |
| `sky` | number | 1 | How much of it covers the sky: 0 leaves it clear |
| `from_sky` | number | 0 | How much of its color is the sky's behind it instead of its own: 1 suits any hour of an atmosphere |
| `sun_glow` | number | 0 | How much brighter it is towards the sun: 1 as in life, 0 the same every way. With the sun's shadows on, light through a window or a crown is a shaft |
| `lamp_glow` | number | 0 | How much of the lamps' light shows in it: a spot light's cone, a point light's halo. 1 as in life, thin fog needs 5-20 to be seen; 0 none |

## Callbacks

What the engine calls in an entity's script, besides `on_start( self )`,
`on_fixed_update( self, dt )`, `on_update( self, dt )` and `on_destroy( self )`:

- `on_player_joined( self, player: number )`
- `on_player_left( self, player: number )`
- `on_synced( self, name: string )`
- `on_arrive( self, reached: boolean )`
- `on_collision( self, other: entity, point: vector, normal: vector )`
- `on_trigger_enter( self, other: entity )`
- `on_trigger_exit( self, other: entity )`
- `on_joint_break( self )`
- `on_animation_event( self, name: string )`
- `on_language_change( self, language: string )`
- `on_click( self )`
- `on_change( self, value: number | boolean | string )`
- `on_submit( self, text: string )`
