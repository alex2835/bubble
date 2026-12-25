# Навигация: кто сам находит дорогу

Враг догоняет игрока, житель гуляет по двору, отряд обходит стену. Скрипт говорит
только, **куда** идти, а дорогу находит движок. Для этого нужны два компонента:

- `navmesh` - коробка, внутри которой движок ищет, где можно ходить. Одна на уровень.
- `nav_agent` - на каждом, кто ходит сам.

Все поля - в [справочнике](components.md#navigation).

## Рецепт: двор и житель

```
navmesh           transform, navmesh
guard             transform, character_controller, nav_agent, script
    body          transform, model
```

1. Создайте пустую сущность в середине уровня и добавьте `navmesh`. В `navmesh.size`
   поставьте размер коробки: пол и всё, на что можно подняться, должны быть внутри.
2. Не снимайте с неё выделение. Во вьюпорте синим видно, где можно ходить: яркая
   линия - край. Подвиньте стену, и край сразу перестроится.
3. Поставьте жителя на пол и напишите скрипт:

```luau
local P = props { radius = 8, pause = 2 }
local L = locals { l_home = vector.create( 0, 0, 0 ) }
type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_start( self: Self )
    self.l_home = self.entity.transform.position
    local agent = self.entity.nav_agent
    start( function()
        while true do
            local place = navigation.random_point( self.l_home, self.radius )
            if place then
                agent:go_to( place )
                wait_until( function() return not agent.moving end )
            end
            wait( self.pause )
        end
    end )
end
```

## Где можно ходить

Земля берётся из **коллайдеров, которые стоят на месте**: `box_collider`,
`mesh_collider` и другие без `rigid_body`. Модель без коллайдера навигация не видит.
Триггеры, персонажи и тела с `rigid_body` землёй не считаются.

Навмеш строится сам, когда уровень запускается, сохранять его не нужно. Если стена
появилась, исчезла или сдвинулась, перестраивается только место вокруг неё.

| Поле | Что значит |
| --- | --- |
| `navmesh.radius` | насколько близко к стене можно подойти. Как у `character_controller.radius` |
| `navmesh.height` | под что можно пройти |
| `navmesh.step_height`, `navmesh.max_slope` | на какую ступеньку и какой склон можно подняться |
| `navmesh.cell` | точность. Не проходят в узкую дверь - уменьшите, но уровень будет строиться дольше |
| `navmesh.ignores` | слои `collision.layer`, которых для этого навмеша нет |

Для великана поставьте второй `navmesh` рядом, с другим `radius` и `height`. Агент
сам выберет тот, который подходит его `nav_agent.radius`.

## Кто ходит

- **С `character_controller`** агент ходит как персонаж: падает, берёт ступеньки, едет
  на платформе. Так лучше для всех, кто дерётся и толкается. Скрипту движения ему не
  нужно, гравитацию агент добавляет сам.
- **Без него** агент двигает `transform` по земле. Так дешевле, но если в него должны
  попадать пули, добавьте коллайдер и `rigid_body` с `rigid_body.kinematic`.

Агент поворачивает сущность вперёд, то есть своим **-Z**. Модель из Mixamo смотрит в
+Z: положите её ребёнком и поверните на 180°.

Агенты обходят друг друга и других персонажей. Если это не нужно, выключите
`nav_agent.avoid`.

## Рецепт: погоня

Говорить `go_to` можно сколько угодно раз: агент перестроит путь, только когда цель
заметно сдвинулась.

```luau
local P = props { player = entity(), sight = 10, bite = 1.5 }
type Self = typeof( P ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local agent = self.entity.nav_agent
    local target = self.player.transform.position
    local distance = vector.magnitude( target - self.entity.transform.position )
    if distance < self.bite or distance > self.sight then
        agent:stop()
    else
        agent:go_to( target )
    end
end
```

## Дошёл или нет

`on_arrive` приходит один раз. `reached` ложно, если дороги нет: агент дошёл до
ближайшего места, цель стоит не на навмеше или путь надолго загородили.

```luau
type Self = { entity: entity }

function on_arrive( self: Self, reached: boolean )
    if reached then
        emit( "guard_in_place" )
    end
end
```

`nav_agent.stop_distance` - за сколько метров до цели считать, что дошёл. Если цель -
другой персонаж, поставьте 1-1.5, чтобы не упираться в него.

## Рецепт: дверь

Дверь двигается, значит у неё есть `rigid_body`, и навигация её не замечает: агенты
пойдут сквозь закрытую и упрутся. Добавьте `nav_obstacle`, и пока дверь стоит на месте,
она загораживает путь, а как только поехала, путь свободен.

```
door              transform, model, box_collider, rigid_body (kinematic вкл), nav_obstacle, script
```

То же для ящиков, которыми можно завалить проход. `nav_obstacle.rest` - сколько секунд
предмет должен пролежать, прежде чем его начнут обходить.

## Из скрипта

| Что | Зачем |
| --- | --- |
| `nav_agent:go_to( point )`, `nav_agent:stop()` | идти, остановиться |
| `nav_agent.moving` | идёт ли сейчас |
| `nav_agent.remaining` | сколько метров осталось по дороге |
| `nav_agent.velocity` | скорость, например для анимации шага |
| `navigation.find_path( from, to )` | точки пути или `nil`, если дойти нельзя |
| `navigation.nearest( point, reach )` | ближайшее место, где можно стоять. `reach` - как далеко искать, без него 5 |
| `navigation.random_point( centre, radius )` | случайное место, до которого есть дорога |

Пока модели уровня загружаются, `navigation` возвращает `nil`, а агент с целью ждёт.

Анимация шага - одна строка: передайте скорость в параметр графа.

```luau
type Self = { entity: entity }

function on_update( self: Self, dt: number )
    self.entity.animator:set( "speed", vector.magnitude( self.entity.nav_agent.velocity ) )
end
```

Чтобы двигать агента самому, выключите `nav_agent.move`: он будет только считать
`nav_agent.velocity`.

## Рецепт: толпа

Каждый человек - префаб: `transform`, `nav_agent`, `script`, а под ним ребёнком тело с
`model` и `animator`. Скрипт на пустой сущности расставляет их по площади:

```luau
local P = props { person = asset( "prefabs/stroller.prefab" ), count = 200, half = 30 }
type Self = typeof( P ) & { entity: entity }

function on_start( self: Self )
    start( function()
        for index = 1, self.count do
            local x, z = ( math.random() * 2 - 1 ) * self.half, ( math.random() * 2 - 1 ) * self.half
            local place = navigation.nearest( self.entity.transform.position + vector.create( x, 0, z ) )
            if place then
                spawn( self.person, nil, place )
            end
            -- Не всех в одном кадре, иначе он затянется.
            if index % 50 == 0 then
                wait( 0 )
            end
        end
    end )
end
```

Друг друга они обходят сами. Чтобы и игрок не проходил сквозь них, дайте каждому
`capsule_collider` и `rigid_body` с `rigid_body.kinematic`. Живая толпа - площадка «Толпа» в
проекте `features`.

Двести человек стоят около полутора миллисекунд кадра, тысяча - шесть-семь, две тысячи
уже не успевают за 60 кадрами в секунду. Больше всего уходит на навигацию и на
`on_update` каждого: чем он короче, тем больше людей. Сколько уходит у вас, покажет
[`--timings`](building.md#сколько-стоит-кадр).

## Если не идёт

| Что видно | Почему |
| --- | --- |
| Синего нет совсем | пол без коллайдера, вне коробки `navmesh.size` или с `rigid_body` |
| Дверной проём не проходим | он уже двух `navmesh.radius`. Уменьшите `radius` или `cell` |
| Стоит, в журнале `on no navmesh` | агент стоит не на синем, или его с него столкнули |
| Идёт сквозь ящики | у них `rigid_body`: добавьте `nav_obstacle` |
| Коллайдер агента остался на старте | нужен `rigid_body` с `rigid_body.kinematic` или `character_controller` |
| Идёт спиной вперёд | модель смотрит в +Z: поверните её на 180° внутри сущности |

Пока агенты не прыгают и не лазают по лестницам: путь идёт только по земле.
