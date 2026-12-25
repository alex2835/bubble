# Механики игры

Из чего складывается игра: предметы, которые можно использовать, здоровье и урон,
ящик в руках, возвращение после смерти. Движок даёт для этого тела, триггеры и
события, а сами механики - короткие скрипты. Готовые лежат в проекте `features`
песочницы, уровень `levels/mechanics.scene`: их можно взять в свою игру.

## Главный приём: спросить событием

`emit` вызывает подписчиков сразу, до следующей строки. Таблица в событии одна на
всех, поэтому подписчик может записать в неё ответ. Так один скрипт спрашивает
остальных, ничего о них не зная.

Удар перед тем, как снять здоровье, спрашивает, не ослабит ли его кто-нибудь:

```luau
type Self = { entity: entity }

type Hit = { amount: number, at: vector }

function on_start( self: Self )
    on( "hurt", function( self: Self, whom: entity, hit: Hit )
        if whom ~= self.entity then
            return
        end
        -- Щит, броня и кувырок слышат это и уменьшают hit.amount.
        emit( "before_hurt", whom, hit )
        print( "осталось урона", hit.amount )
    end )
end
```

Щит не трогает ни скрипт здоровья, ни скрипт врага:

```luau
local P = props {
    keeps = prop( 0.7, { min = 0, max = 1, tooltip = "a share of a hit" } ),
}

type Self = typeof( P ) & { entity: entity }

type Hit = { amount: number, at: vector }

function on_start( self: Self )
    on( "before_hurt", function( self: Self, whom: entity, hit: Hit )
        if whom == self.entity.parent then
            hit.amount *= 1 - self.keeps
        end
    end )
end
```

- Первым в событии идёт тот, кого оно касается: событие слышат все, и каждый
  сверяет `whom` со своей сущностью.
- Подписчики вызываются в том порядке, в котором подписались. Не рассчитывайте,
  что щит услышит раньше брони: пусть каждый только умножает.
- У сущности один скрипт, поэтому умение - это дочерняя сущность со своим скриптом,
  а хозяин - `self.entity.parent`. Ящику дают здоровье, просто добавив ребёнка.

## Рецепт: использовать предмет

Дверь, рычаг и сундук ничего не знают о клавише. Игрок каждый шаг спрашивает, что
рядом можно использовать, и лучший из предметов вписывает себя:

```luau
type Self = { entity: entity }

type Seek = { from: vector, nearest: number, thing: entity? }

function on_start( self: Self )
    on( "seek_use", function( self: Self, seek: Seek )
        local far = vector.magnitude( self.entity.transform.position - seek.from )
        if far < seek.nearest then
            seek.nearest = far
            seek.thing = self.entity
        end
    end )
    on( "used", function( self: Self, thing: entity )
        if thing == self.entity then
            print( "меня использовали" )
        end
    end )
end
```

Скрипт игрока:

```luau
type Self = { entity: entity }

type Seek = { from: vector, nearest: number, thing: entity? }

function on_fixed_update( self: Self, dt: number )
    local seek: Seek = { from = self.entity.transform.position, nearest = 1.8 }
    emit( "seek_use", seek )
    if seek.thing and input.pressed( "use" ) then
        emit( "used", seek.thing )
    end
end
```

В `features` то же самое полнее: `interactable.luau` учитывает, куда смотрит
персонаж, подсвечивает предмет и умеет удержание клавиши, а `interactor.luau`
показывает подсказку с клавишей, взятой из настроек игрока.

| Предмет | Из чего сделан |
| --- | --- |
| дверь | кинематическое `rigid_body` на петле, `swing_door.luau`, ребёнок `interactable.luau` |
| рычаг | `lever.luau` говорит `switched`, лампы слушают его через `glows.luau` |
| сундук | `chest.luau`, у `interactable.luau` поле `hold` 0.8 с |
| плита и ворота | `plate.luau` взвешивает тех, кто на ней; `slider.luau` двигает ворота, пока включено всё из `by` |

## Рецепт: здоровье и урон

```
crate             transform, model, box_collider, rigid_body
    health        transform, script health.luau (most 30)
    breaks        transform, script breakable.luau
```

- `health.luau` слышит `hurt`, `blast`, `blow` и `heal`, а говорит `health_changed`,
  `hurt_taken` и `died`. Полоска над головой, цифры урона и разрушение - отдельные
  слушатели этих событий.
- `grace` - секунды неуязвимости после удара. Без них зона огня сняла бы всё за миг.
- `feels` перечисляет виды урона, которые предмет чувствует. Стена с `feels`
  из одного `"blast"` поддаётся взрыву, но не мечу.
- `hazard.luau` на триггере бьёт того, кто внутри, раз в `every` секунд; с `push` больше
  150 сбивает с ног. Кувырок спасает: персонаж обнуляет `hit.amount` в `before_hurt`.
- Бочка - это тот же `breakable.luau` с `blast` больше нуля. Взрыв ранит соседние бочки,
  и они идут цепочкой.

Урон от столкновения считайте по скорости **до** удара: в `on_collision` тело уже
отскочило. Запоминайте её каждый шаг.

```luau
local L = locals { l_velocity = vector.create( 0, 0, 0 ) }

type Self = typeof( L ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    self.l_velocity = self.entity.rigid_body.velocity
end

function on_collision( self: Self, other: entity, point: vector, normal: vector )
    local speed = math.abs( vector.dot( self.l_velocity, normal ) )
    if speed > 5 then
        emit( "hurt", other, { amount = ( speed - 5 ) * 5, at = point } )
    end
end
```

## Рецепт: взять, нести, бросить

Взятый ящик остаётся телом: его не приклеивают к руке, а каждый шаг дают скорость к
точке перед грудью. Поэтому он упирается в стены и толкает то, что на пути.

```luau
local P = props {
    thing = entity(),
}

type Self = typeof( P ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    if not self.thing.alive then
        return
    end
    local goal = self.entity.transform.position + vector.create( 0, 1.1, -0.7 )
    local way = goal - self.thing.transform.position
    -- Треть пути за шаг: быстро, но без рывка.
    self.thing.rigid_body.velocity = way * ( 0.3 / dt )
    if input.pressed( "attack" ) then
        self.thing.rigid_body.velocity = vector.create( 0, 5, -10 )
        self.thing = entity()
    end
end
```

- Пока предмет в руках, его `collision.ignores` содержит слой игрока, иначе ящик
  толкал бы того, кто его несёт. Слой возвращают чуть позже броска.
- Руки ложатся на бока ящика через `limb_ik`: его сущности ставят по сторонам
  предмета, а `limb_ik.weight` плавно поднимают до 1.
- Дальше метра от рук предмет выпускают: он застрял за углом.
- Только что созданному телу можно сразу задать `rigid_body.velocity`, даже если модель
  его коллайдера ещё загружается: оно полетит, как только появится.

## Рецепт: костёр и возвращение

```
checkpoint        transform, box_collider, collision (trigger вкл), script checkpoint.luau
```

`checkpoint.luau` говорит `checkpoint`, когда на него встали. `respawn.luau` у игрока
помнит последний, а на `died` ждёт, затемняет экран и ставит игрока туда. Падение
ниже `below` - тоже смерть.

- Затемнение - `ui_image` во весь экран, у которого `tween` меняет прозрачность.
- Событие `revive` возвращает здоровье, `respawned` слышат те, кому нужно начать заново:
  враги, ловушки, головоломки.
- Чтобы костёр помнился после выхода из игры, сохраните его имя через `save.write`:
  [Скрипты](scripts.md).

## Как добавить свою механику

1. Решите, кто спрашивает и кто отвечает, и назовите событие словом, понятным без кода.
2. Сделайте умение дочерней сущностью: его можно снять, и остальное продолжит работать.
3. Не обращайтесь к чужому скрипту напрямую. Если понадобились его данные, спросите
   их событием с таблицей.
