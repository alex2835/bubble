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

Лучи и сферы находят **тела**: персонажей и триггеры они не видят. Луч,
попавший в деталь составного тела, возвращает сущность с `rigid_body`.

## Трение и отскок пола

У движущегося тела они свои: `rigid_body.friction` и `rigid_body.restitution`. У
пола и стен `rigid_body` нет, поэтому там их задаёт `collision`: лёд - это пол с
`collision.friction` = 0.02, батут - с `collision.restitution` = 0.9.
