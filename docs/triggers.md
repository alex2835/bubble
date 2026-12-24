# Триггеры, слои и лучи

Кто с кем сталкивается, говорит компонент `collision`. Ставят его на сущность, у
которой есть тело: рядом с `rigid_body`, с коллайдером или с
`character_controller`. Без него тело на слое `default` и сталкивается со всеми.

## Рецепт: зона, которая замечает игрока

```
zone              transform, box_collider, collision (trigger вкл), script
```

Включите `collision.trigger`: зона никого не останавливает, но сообщает, кто
вошёл и вышел.

```luau
type Self = { entity: entity }

function on_trigger_enter( self: Self, other: entity )
    if other:has( "character_controller" ) then
        emit( "zone_entered" )
    end
end

function on_trigger_exit( self: Self, other: entity )
    -- Вышел или исчез внутри: у исчезнувшего ничего не спросишь.
    if other.alive and other:has( "character_controller" ) then
        emit( "zone_left" )
    end
end
```

- Сообщение получают оба: скрипт зоны и скрипт вошедшего.
- Замечаются тела с `rigid_body` и персонажи. Стены и пол - нет.
- Если тот, кто внутри, уничтожен, `on_trigger_exit` всё равно придёт. Проверяйте
  `other.alive`, прежде чем к нему обращаться.
- Триггер с `rigid_body` едет вместе со своей сущностью: зона вокруг врага.

## Рецепт: монета

```
coin              transform, model, sphere_collider, collision (trigger вкл), script
```

```luau
local P = props { sound = asset( "sounds/coin.wav" ) }
type Self = typeof( P ) & { entity: entity }

function on_trigger_enter( self: Self, other: entity )
    if not other:has( "character_controller" ) then
        return
    end
    audio.play_sound_at( self.sound, self.entity.transform.position )
    emit( "coin_taken" )
    self.entity:destroy()
end
```

Сделайте монету префабом, и её можно будет расставлять перетаскиванием.

## Слои

`collision.layer` - любое имя: `player`, `enemy`, `bullet`, `glass`. Заводить
список заранее не нужно. `collision.ignores` - имена слоёв, сквозь которые тело
проходит. Достаточно, чтобы один из двоих игнорировал другого.

### Рецепт: пули не задевают стрелка и друг друга

| Сущность | `layer` | `ignores` |
| --- | --- | --- |
| игрок | `player` | |
| пуля | `bullet` | `player`, `bullet` |

### Рецепт: дверь, сквозь которую проходит только игрок

У двери `layer` = `gate`, `ignores` = `player`.

Триггеры слушаются тех же правил: зона, у которой в `ignores` стоит `bullet`, пуль
не замечает.

## Столкновения

`on_collision` приходит обоим, один раз, когда тела коснулись друг друга.
`normal` смотрит наружу из того, во что ударились.

```luau
local P = props { sound = asset( "sounds/hit.wav" ), loud_at = 8 }
type Self = typeof( P ) & { entity: entity }

function on_collision( self: Self, other: entity, point: vector, normal: vector )
    local speed = vector.magnitude( self.entity.rigid_body.velocity )
    if speed > 1 then
        audio.play_sound_at( self.sound, point, math.min( speed / self.loud_at, 1 ) )
    end
end
```

## Лучи и сферы

`physics.raycast( откуда, куда, слои? )` находит первое тело на пути или `nil`.
Третий аргумент - слои, которые луч не замечает.

```luau
local P = props { reach = 50, force = 10 }
type Self = typeof( P ) & { entity: entity }

function on_update( self: Self, dt: number )
    if not input.pressed( "action" ) then
        return
    end
    local from = self.entity.transform.position
    local yaw = self.entity.transform.rotation.y
    local ahead = vector.create( -math.sin( yaw ), 0, -math.cos( yaw ) )
    local hit = physics.raycast( from, from + ahead * self.reach, { "player", "glass" } )
    if hit then
        debug_draw.line( from, hit.point, color( 1, 0, 0 ) )
        if hit.entity:has( "rigid_body" ) then
            hit.entity.rigid_body:apply_impulse( ahead * self.force )
        end
    end
end
```

`physics.overlap_sphere( центр, радиус, слои? )` возвращает все тела, которых
касается сфера: взрыв, поиск целей.

`physics.sphere_cast( откуда, куда, радиус, слои? )` - толстый луч: шар катится
по прямой до первого тела. Отвечает как `raycast`, а `distance` - сколько прошёл
центр шара. Тонкий луч проскакивает рядом с углом или в щель, шар - нет.

Лучи и сферы находят **тела**: персонажей и триггеры они не видят. Луч,
попавший в деталь составного тела, возвращает сущность с `rigid_body`.

## Рецепт: камера не проваливается в стены

Камера - дочерняя сущность игрока и стоит позади него. Каждый кадр от игрока к
ней катится веер шаров:

- **средний** говорит, докуда можно: где он остановился, дальше камере нельзя;
- **боковые** предупреждают заранее. Чем ближе шар к середине, тем сильнее он
  притягивает, поэтому у дерева камера подъезжает плавно, ещё до того, как ствол
  её закроет, а не прыгает.

```luau
local P = props {
    pivot_height = 1.4,
    radius = 6,
    margin = prop( 0.25, { min = 0.05, max = 1, tooltip = "meters off a wall" } ),
    -- How far to a side the fan looks.
    spread = prop( 0.7, { min = 0, max = 1.5, tooltip = "radians" } ),
    -- Layers it looks through.
    through = { "loose" },
}
local L = locals { l_yaw = 0, l_pitch = -0.3, l_distance = 6 }
type Self = typeof( P ) & typeof( L ) & { entity: entity }

local SIDE_BALLS = 8
-- Up to this share of the spread a ball draws the camera in all the way.
local FULL = 0.35

local function behind( yaw: number, pitch: number ): vector
    return vector.create( math.cos( pitch ) * math.sin( yaw ), -math.sin( pitch ), math.cos( pitch ) * math.cos( yaw ) )
end

local function room( self: Self, from: vector, back: vector ): number
    local hit = physics.sphere_cast( from, from + back * self.radius, self.margin, self.through )
    return if hit then hit.distance else self.radius
end

function on_update( self: Self, dt: number )
    self.l_yaw -= input.axis( "look_x" )
    self.l_pitch = math.clamp( self.l_pitch - input.axis( "look_y" ), -1.4, 0.6 )
    local yaw, pitch = self.l_yaw, self.l_pitch
    local pivot = vector.create( 0, self.pivot_height, 0 )
    local player = self.entity.parent
    if not player then
        return
    end

    local from = player.transform.position + pivot
    local most = room( self, from, behind( yaw, pitch ) )
    local wanted = most
    for step = 1, SIDE_BALLS do
        local aside = step / ( SIDE_BALLS + 1 )
        local past = math.max( 0, aside - FULL ) / ( 1 - FULL )
        local ease = past * past * ( 3 - 2 * past )
        for side = -1, 1, 2 do
            local free = room( self, from, behind( yaw + side * aside * self.spread, pitch ) )
            wanted = math.min( wanted, free + ( self.radius - free ) * ease )
        end
    end

    -- Nearer quickly, back slowly, and never past the middle one.
    local speed = if wanted < self.l_distance then 16 else 3
    self.l_distance += ( wanted - self.l_distance ) * ( 1 - math.exp( -speed * dt ) )
    self.l_distance = math.min( most, self.l_distance )
    self.entity.transform.position = pivot + behind( yaw, pitch ) * self.l_distance
    self.entity.transform.rotation = vector.create( pitch, yaw, 0 )
end
```

- Игрок стоит в корне уровня и сам не поворачивается: поворачивается его модель,
  иначе камеру унесёт вместе с ним.
- Точка `pivot` должна быть внутри капсулы персонажа и дальше `margin` от её
  края, иначе у стены шар начнёт путь уже в ней.
- Мячам, гильзам и другой мелочи дайте `collision.layer` `loose`, чтобы камера
  из-за них не дёргалась.
- Камера не видит того, у чего нет коллайдера: листвы, травы, вывесок.
- Семнадцать шаров в кадр - это около 0,06 мс даже в лесу.

## Трение и отскок пола

У движущегося тела они свои: `rigid_body.friction` и `rigid_body.restitution`. У
пола и стен `rigid_body` нет, поэтому там их задаёт `collision`: лёд - это пол с
`collision.friction` = 0.02, батут - с `collision.restitution` = 0.9.
