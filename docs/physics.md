# Физика

Два вида компонентов, и нужны обычно оба:

- **коллайдер** - форма: `box_collider`, `sphere_collider`, `capsule_collider`,
  `convex_collider`, `mesh_collider`;
- **`rigid_body`** - то, что заставляет форму двигаться.

| Что на сущности | Что получится |
| --- | --- |
| только коллайдер | стоит на месте: пол, стена |
| коллайдер и `rigid_body` | падает, катится, толкается |
| коллайдер и `rigid_body` с `kinematic` | движется скриптом и толкает других: лифт, дверь |
| только `rigid_body` | ничего: нужен коллайдер на ней или под ней |

Все поля - в [справочнике](components.md#physics).

## Какой коллайдер выбрать

- Простая форма всегда лучше: она быстрее и устойчивее.
- `convex_collider` обтягивает модель, как плёнкой: камень, бочка. Вмятины и
  дыры исчезают.
- `mesh_collider` повторяет модель точно, но **не двигается**: это земля и дома.
- На одной сущности может быть один коллайдер. Сложную форму собирайте из
  нескольких, как ниже.

## Рецепт: гантель, стол, любое составное тело

Одно тело из нескольких форм - это `rigid_body` на родителе и коллайдеры на
детях:

```
dumbbell          transform, rigid_body
    bar           transform, box_collider, model
    left          transform, sphere_collider, model
    right         transform, sphere_collider, model
```

Детям `rigid_body` не ставьте: ребёнок со своим `rigid_body` станет отдельным
телом. Центр тяжести движок считает сам. Компонент `collision` и скрипт с
`on_collision` ставьте на родителя: тело - это он.

## Рецепт: движущаяся платформа

Платформа: коллайдер, `rigid_body` с включённым `kinematic` и скрипт.

```luau
local P = props {
    -- Метры в стороны от места, где она стоит.
    amplitude = 3,
    rate = prop( 1, { min = 0.1, max = 5, tooltip = "Radians a second" } ),
}

local L = locals {
    l_time = 0,
    l_origin = vector.zero,
}

type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_start( self: Self )
    self.l_origin = self.entity.transform.position
end

-- В on_fixed_update: физика идёт такими же шагами.
function on_fixed_update( self: Self, dt: number )
    self.l_time += dt
    local shift = math.sin( self.l_time * self.rate ) * self.amplitude
    self.entity.transform.position = self.l_origin + vector.create( shift, 0, 0 )
end
```

Обычное тело (не `kinematic`) так двигать не надо: для него есть скорость,
толчок и сила.

```luau
type Self = { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local body = self.entity.rigid_body
    if input.pressed( "jump" ) then
        body:apply_impulse( vector.create( 0, 5, 0 ) )    -- один раз
    end
    if input.down( "action" ) then
        body:add_force( vector.create( 0, 0, -20 ) )      -- пока держим
    end
end
```

## Рецепт: персонаж

`character_controller` - капсула, которая ходит, а не катается. Начало сущности
у ног. Он не падает сам: скорость целиком, с гравитацией и прыжком, задаёт
скрипт. Ступеньки и склоны он берёт сам.

```luau
local P = props { speed = 6, jump_speed = 6 }
local L = locals { l_rise = 0 }

type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local body = self.entity.character_controller
    if body.on_ground and self.l_rise <= 0 then
        self.l_rise = if input.pressed( "jump" ) then self.jump_speed else 0
    else
        self.l_rise += physics.gravity().y * dt
    end
    local walk = vector.create( input.axis( "move_x" ), 0, -input.axis( "move_z" ) ) * self.speed
    -- ground_velocity: чтобы ехать вместе с платформой.
    body.velocity = walk + vector.create( 0, self.l_rise, 0 ) + body.ground_velocity
end
```

Ни `rigid_body`, ни коллайдер персонажу не нужны.

Персонажа, которого двигает не он сам - ролик, лифт, другая машина в
[игре по сети](network.md) - переключите в `character_controller.kinematic`: он встаёт
туда, куда скрипт поставил `transform.position`, `velocity` не слушает, а
`on_ground` по-прежнему говорит правду.

Чтобы камера за персонажем не проваливалась в стены, возьмите
[рецепт камеры](triggers.md).

## Соединения

`joint` ставят на тело, а в `joint.connected` указывают, к чему оно
прикреплено: перетащите туда сущность из дерева. Если поле пустое, тело
прикреплено к миру.

| `joint.kind` | Что разрешает | Пример |
| --- | --- | --- |
| `fixed` | ничего | приваренная полка |
| `hinge` | вращаться вокруг `axis` | дверь, колесо |
| `slider` | ездить вдоль `axis` | лифт, ящик |
| `distance` | всё, кроме расстояния | верёвка |
| `swing_twist` | качаться и крутиться до предела | плечо |

`joint.anchor` - точка крепления в координатах **самой сущности**. Если у
сущности есть масштаб, он действует и здесь: у доски из куба с масштабом
(2, 0.1, 1) край находится в точке 0.5, а не 1.

### Рецепт: дверь

```
door
    frame         transform, box_collider
    leaf          transform, box_collider, rigid_body, joint
```

У `leaf`:

- `joint.kind` = `hinge`, `connected` = `frame`;
- `anchor` = (-0.5, 0, 0): левый край створки;
- `axis` = (0, 1, 0): петли вертикальные;
- `min` = -1.6, `max` = 1.6: на 90° в обе стороны, здесь в радианах;
- чтобы закрывалась сама: `motor` = `position`, `target` = 0, `max_force` = 40.

### Рецепт: мост из досок

```
bridge
    post_left     transform, box_collider
    plank_0       transform, box_collider, rigid_body, joint -> post_left
    plank_1       transform, box_collider, rigid_body, joint -> plank_0
    ...
    plank_7       transform, box_collider, rigid_body, joint -> plank_6
        to_post   transform, joint -> post_right
    post_right    transform, box_collider
```

1. Столбы - только коллайдеры, поэтому они стоят.
2. Сделайте одну доску: `rigid_body` с `mass` 3, `joint` с `kind` = `hinge`,
   `axis` = (0, 0, 1), `anchor` = (-0.54, 0, 0). Это чуть левее края, на
   середине щели.
3. Размножьте её через **Ctrl+D**, сдвиньте каждую на свой шаг и в `connected`
   укажите предыдущую.
4. У последней доски два соседа, а `joint` на сущности один. Второй поставьте на
   пустого ребёнка `to_post`: соединение ребёнка держит тело родителя.

Чтобы мост обрывался, поставьте доскам `joint.break_force`, например 2000.
Скрипт доски узнает об этом в `on_joint_break( self )`.

### Рецепт: лифт

`joint.kind` = `slider`, `axis` = (0, 1, 0), `min` = 0, `max` = 3.5,
`motor` = `position`, `max_force` = 20000. Скрипт меняет цель:

```luau
local P = props { top = 3 }
type Self = typeof( P ) & { entity: entity }

function on_update( self: Self, dt: number )
    if input.pressed( "action" ) then
        local joint = self.entity.joint
        joint.target = if joint.target > 0 then 0 else self.top
    end
end
```

`max_force` должна быть больше веса: 50 кг - это уже около 500 ньютонов.

## Рецепт: машина

```
car                       transform, rigid_body (mass 1000), vehicle, script
    chassis               transform, box_collider, model
    wheel_front_left      transform, vehicle_wheel (max_steer 30°, drive выкл)
        tyre              transform, model
    wheel_front_right     то же
    wheel_back_left       transform, vehicle_wheel (drive вкл, handbrake вкл)
        tyre              transform, model
    wheel_back_right      то же
```

1. Перед машины смотрит вдоль -Z.
2. Сущность колеса ставьте туда, где колесо **висит**, когда машина поднята.
   Вверх оно ходит на `vehicle_wheel.suspension`.
3. Модель колеса - ребёнок сущности колеса: он крутится и поворачивается сам.
4. Рулить машиной должен скрипт:

```luau
type Self = { entity: entity }

function on_update( self: Self, dt: number )
    local vehicle = self.entity.vehicle
    vehicle.throttle = input.axis( "throttle" )
    vehicle.steer = input.axis( "steer" )
    vehicle.brake = if input.down( "brake" ) then 1 else 0
end
```

| Хочется | Что менять |
| --- | --- |
| быстрее разгоняться | `vehicle.engine_torque` больше, `rigid_body.mass` меньше |
| выше предельная скорость | `vehicle.max_rpm` больше, `rigid_body.linear_damping` меньше |
| не переворачиваться | `vehicle.mass_offset` вниз, например (0, -0.4, 0), или меньше `vehicle.max_tilt` |
| дрифт | `vehicle_wheel.grip` у задних колёс 0.6-0.8 |
| жёстче подвеска | `vehicle_wheel.stiffness` 2-3 |

Скорость для приборов - `vehicle.speed` в метрах в секунду, обороты -
`vehicle.rpm`, передача - `vehicle.gear`.

## Рецепт: рэгдолл

`ragdoll` ставят на ту же сущность, где `model` со скелетом и `animator`. Тела
для костей движок делает сам. Пока `ragdoll.active` выключен, работает
анимация; как только включится, персонаж падает из той позы, в которой был.
Руки и ноги при этом не замирают: каждая кость начинает с той скоростью, с какой
двигалась в анимации, и бегущий падает посреди шага. Под `character_controller`
к этому прибавляется скорость персонажа.

```luau
local P = props { push = vector.create( 0, 60, -260 ) }
type Self = typeof( P ) & { entity: entity }

function on_update( self: Self, dt: number )
    if input.pressed( "action" ) then
        local ragdoll = self.entity.ragdoll
        ragdoll.active = not ragdoll.active
        if ragdoll.active then
            ragdoll:push( self.push )
        end
    end
end
```

Когда рэгдолл выключают, сущность встаёт там, где лежит таз, и анимация
продолжается оттуда: поза плавно переходит из той, в которой он лежал. Меч,
плащ и всё, что висит на костях по `bone_attachment`, падает вместе с ним.

### Рецепт: оседает, а не падает мешком

Тело, у которого сразу отпустили все суставы, падает как тряпка. Живое ещё
мгновение держится: `ragdoll.stiffness` тянет суставы к той позе, из которой оно
упало. 1 - примерно как человек держит себя сам, 0 - обмякло. Скрипт включает
рэгдолл жёстким и за полсекунды отпускает:

```luau
local L = locals { l_held = 0 }
type Self = typeof( L ) & { entity: entity }

function on_start( self: Self )
    on( "shot_dead", function( self: Self, whom: entity, point: vector, way: vector )
        if whom ~= self.entity then
            return
        end
        local ragdoll = self.entity.ragdoll
        self.l_held = 0.6
        ragdoll.stiffness = 0.6
        ragdoll.active = true
        ragdoll:push( way * 90, point )
    end )
end

function on_fixed_update( self: Self, dt: number )
    if self.l_held > 0 then
        self.l_held = math.max( self.l_held - dt, 0 )
        self.entity.ragdoll.stiffness = self.l_held
    end
end
```

Второй аргумент `ragdoll:push` - место удара в мире. Толчок достаётся больше тем
костям, что рядом: выстрел в плечо разворачивает, в ногу - выбивает её из-под тела.
Без него толкает всё тело сразу. Куда именно попали и в какую кость, говорит
[model:raycast](mechanics.md#рецепт-куда-попала-пуля).

### Рецепт: упал и встал

Нужны два клипа, со спины и с живота, и два состояния в графе, в которые ведут
переходы от `*` по триггерам:

```json anim
{
  "parameters": { "rise_back": "trigger", "rise_front": "trigger" },
  "entry": "idle",
  "states": {
    "idle": { "clip": "idle_loop" },
    "rise_back": { "clip": "lay_to_idle", "loop": false },
    "rise_front": { "clip": "lay_front_to_idle", "loop": false }
  },
  "transitions": [
    { "from": "*", "to": "rise_back", "when": "rise_back", "duration": 0.45, "interrupt": true },
    { "from": "*", "to": "rise_front", "when": "rise_front", "duration": 0.45, "interrupt": true },
    { "from": "rise_back", "to": "idle", "exit_time": 0.95, "duration": 0.25 },
    { "from": "rise_front", "to": "idle", "exit_time": 0.95, "duration": 0.25 }
  ]
}
```

Скрипт ждёт, пока тело затихнет, и смотрит, как оно лежит:

```luau
local L = locals { l_still = 0 }
type Self = typeof( L ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local ragdoll = self.entity.ragdoll
    if not ragdoll.active then
        return
    end
    local still = vector.magnitude( ragdoll.velocity ) < 0.4
    self.l_still = if still then self.l_still + dt else 0
    if self.l_still > 0.7 then
        self.l_still = 0
        local up = ragdoll.facing_up
        ragdoll.active = false
        self.entity.animator:trigger( if up then "rise_back" else "rise_front" )
    end
end
```

`ragdoll.facing_up` спрашивайте до выключения: после него лежать уже некому.
Клип со спины начинается ногами вперёд, с живота - головой вперёд: туда
сущность и повёрнута, когда встаёт.

Если тело - ребёнок сущности с `character_controller`, пока оно лежит, держите
контроллер у `ragdoll.position`, тогда и камера поедет за ним. Свои кости
контроллеру не мешают. Готовый пример - `man_walk.luau` и `man_body.luau` в
проекте `features`.

Слабый удар ронять не должен: для него есть
[flinch](animation.md#рецепт-тело-поддаётся-удару).

### Рецепт: вертушка сбивает и тащит

Столб с перекладиной - одно тело: на корне `rigid_body` с `rigid_body.kinematic`, под ним
дети с `capsule_collider`, лежащими на боку. Скрипт на корне только поворачивает его:

```luau
local P = props { speed = 50 }
local L = locals { l_angle = 0 }
type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    self.l_angle += math.rad( self.speed ) * dt
    self.entity.transform.rotation = vector.create( 0, self.l_angle, 0 )
end
```

Физика сама толкает всё, что на пути, так быстро, как перекладина там идёт. Чтобы
она не просто выбила ноги, а понесла с собой, в момент удара отдайте телу её
скорость:

```luau
type Self = { entity: entity }

function on_start( self: Self )
    on( "knocked", function( self: Self, whom: entity, goes: vector )
        if whom == self.entity then
            local ragdoll = self.entity.ragdoll
            ragdoll.stiffness = 0.5
            ragdoll.active = true
            ragdoll:push( goes * ( 0.85 * ragdoll.mass ) )
        end
    end )
end
```

- Низ перекладины держите в 5-10 сантиметрах от пола: лежащего она сгребёт, а не
  переедет.
- `on_collision` о персонаже с `character_controller` не говорит. Задела ли его
  перекладина, считает скрипт: расстояние от оси персонажа до её отрезка. Проще, но
  грубее - [триггер](triggers.md) со своим `rigid_body`, который крутится вместе с ней.

Целый уровень на этом - `course.scene` в проекте `range`: `sweeper.luau` крутит и
бьёт, `limp.luau` роняет и поднимает.

Колени, локти и шея сгибаются как у человека, если кости названы как в Mixamo.
Для других скелетов пределы одни на все кости: `ragdoll.swing` и
`ragdoll.twist`.

## Если что-то не так

| Что видно | Почему |
| --- | --- |
| Тело проваливается или не падает | нет коллайдера, или у пола его нет; `mesh_collider` не двигается |
| Не тонет в [воде](water.md) | `rigid_body.buoyancy` больше 1; 0 - тонет как падает |
| Детали разлетаются | у детей свой `rigid_body` |
| Соединение дёргается | массы соседей отличаются больше чем в 10 раз |
| Мост провисает слишком сильно | тяжёлые доски или слишком большие щели |
| Тело под персонажем трясётся | оно намного легче `character_controller.mass` |
| Скользит как по льду | мал `rigid_body.friction`, а у пола - `collision.friction` |

Причину, по которой тело или соединение не создалось, пишет панель **Log**.
Живые примеры лежат в проекте `physics` песочницы, на каждую тему свой уровень.
