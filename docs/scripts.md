# Скрипты

Скрипт - файл `.luau` на сущности, в компоненте `script`. Новый создаёт
**New Script** в панели Assets, двойной щелчок открывает его в вашем редакторе
кода. Сохранили файл - игра подхватила его на ходу, состояние осталось.

## Как он устроен

```luau
-- Настройки: видны в инспекторе, у каждой сущности свои.
local P = props {
    speed = prop( 90, { min = 0, max = 720, tooltip = "Degrees a second" } ),
    target = entity(),
    sound = asset( "sounds/ding.wav" ),
}

-- Своё состояние каждой сущности: в инспекторе и в файле его нет.
local L = locals {
    l_turned = 0,
}

type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_start( self: Self )
    print( `{self.entity.name} started` )
end

function on_update( self: Self, dt: number )
    local turn = math.rad( self.speed ) * dt
    self.l_turned += turn
    self.entity.transform.rotation += vector.create( 0, turn, 0 )
end
```

- `self` - эта сущность вместе с её настройками и состоянием. Настройка читается
  прямо: `self.speed`.
- `local` на уровне файла **один на все сущности** с этим скриптом. То, что у
  каждой своё, кладите в `locals`.
- Типы обязательны: параметры колбэков подписывают, `any` запрещён. Ошибка типа
  видна в панели Log ещё до запуска игры.
- Какие бывают настройки: число, строка, `true`/`false`, `vector`, `color`,
  `asset( "путь" )`, `entity()`, таблица и список из них. Пустому списку нужен
  тип: `{} :: { number }`.

### Когда что вызывается

| Функция | Когда |
| --- | --- |
| `on_start( self )` | один раз, перед первым шагом |
| `on_fixed_update( self, dt )` | 60 раз в секунду: движение тел, физика |
| `on_update( self, dt )` | каждый кадр, и на паузе тоже: камера, ввод, интерфейс |
| `on_destroy( self )` | сущность или скрипт убрали |

Остальные колбэки - `on_collision`, `on_trigger_enter`, `on_click` и другие -
перечислены [в конце справочника](components.md#callbacks).

## Компоненты и другие сущности

```luau
local P = props { lamp = entity() }
type Self = typeof( P ) & { entity: entity }

function on_start( self: Self )
    -- Поле компонента читается и пишется прямо.
    self.lamp.point_light.intensity = 20
    -- Есть ли компонент, добавить, убрать.
    if not self.entity:has( "rigid_body" ) then
        self.entity:add( "rigid_body" )
    end
    -- Ребёнок по имени и сущность по пути от этой: их может не быть.
    local handle = self.entity:child( "handle" )
    if handle then
        handle.transform.scale = vector.one * 2
    end
    local sun = self.entity:find( "/sun" )
    if sun then
        sun.directional_light.color = color( 1, 0.6, 0.4 )
    end
end
```

Ссылку на другую сущность лучше держать настройкой `entity()`: сущность
перетаскивают из дерева в инспектор, а при переименовании ссылка не рвётся.

Обращение к компоненту, которого нет, - ошибка скрипта. После неё эта сущность
перестаёт выполнять скрипт, а остальные работают дальше.

## Ввод

Скрипт спрашивает действия, а не клавиши. Действия и клавиши к ним задаются в
**Edit > Project Settings**. Опечатка в имени действия - ошибка типа.

| Вызов | Что говорит |
| --- | --- |
| `input.pressed( "jump" )` | нажали только что |
| `input.down( "jump" )` | держат |
| `input.released( "jump" )` | отпустили только что |
| `input.axis( "move_x" )` | число: от -1 до 1 у клавиш и стика, сдвиг у мыши |

Ось из двух клавиш - одно действие с двумя привязками, у одной из них масштаб
-1.

## Время: корутины

`start` запускает функцию, которая умеет ждать. `wait( секунды )` ждёт время,
`wait()` - один шаг, `wait_until` - условие.

```luau
local P = props { player = entity(), lift = 2.6 }
type Self = typeof( P ) & { entity: entity }

local function near( self: Self ): boolean
    local offset = self.player.transform.position - self.entity.transform.position
    return vector.magnitude( offset ) < 3
end

function on_start( self: Self )
    start( function()
        local closed = self.entity.transform.position
        while true do
            wait_until( function()
                return near( self )
            end )
            self.entity.transform.position = closed + vector.create( 0, self.lift, 0 )
            wait( 2 )
            self.entity.transform.position = closed
            wait( 1 )
        end
    end )
end
```

Когда сущность исчезает, её корутины останавливаются сами.

## События

`emit` сообщает всем, `on` подписывает. Отправитель не знает, кто слушает.

```luau
local L = locals { l_coins = 0 }
type Self = typeof( L ) & { entity: entity }

function on_start( self: Self )
    on( "coin_taken", function( self: Self )
        self.l_coins += 1
        emit( "coins_changed", self.l_coins )
    end )
end
```

## Префабы

Префаб - заготовка из сущностей, файл `.prefab`. **New Prefab** в панели Assets
создаёт пустой, двойной щелчок открывает. Собрать его можно на месте или
вставить готовое из уровня через Ctrl+C и Ctrl+V. Поменяли префаб - поменялись
все его копии в уровнях, кроме того, что изменено у копии отдельно.

В игре копию создаёт `spawn( префаб, родитель, место )`:

```luau
local P = props { crate = asset( "prefabs/crate.prefab" ), every = 2 }
type Self = typeof( P ) & { entity: entity }

function on_start( self: Self )
    start( function()
        while true do
            local crate = spawn( self.crate, nil, self.entity.transform.position )
            crate.transform.rotation = vector.create( 0, math.random() * math.pi, 0 )
            wait( self.every )
        end
    end )
end
```

Префаб держите настройкой: тогда он загружен заранее.

## Пауза, уровни, выход

```luau
local P = props { next_level = asset( "levels/second.scene" ) }
type Self = typeof( P ) & { entity: entity }

function on_update( self: Self, dt: number )
    if input.pressed( "menu" ) then
        game.pause( not game.paused() )
    end
end

function on_trigger_enter( self: Self, other: entity )
    if other:has( "character_controller" ) then
        game.load_level( self.next_level )
    end
end
```

На паузе стоят физика, анимации и `on_fixed_update`, а `on_update` идёт: иначе с
паузы нечем было бы снять. `game.lock_cursor( true )` прячет курсор для камеры,
`game.quit()` закрывает игру.

## Что помнить между уровнями и сохранения

`progress` - таблица, которая переживает смену уровня. `save` пишет на диск.
Прочитанное может оказаться чем угодно, поэтому тип проверяют.

```luau
type Self = { entity: entity }

function on_start( self: Self )
    on( "coins_changed", function( self: Self, coins: number )
        progress.coins = coins
        save.write( "auto", { coins = coins } )
    end )
    local data = save.read( "auto" )
    if data then
        local coins = data.coins
        if type( coins ) == "number" then
            progress.coins = coins
        end
    end
end
```

## Общий код

Файл без `props` и колбэков, который возвращает таблицу, - библиотека. Другие
берут её через `require`: `"./tween"` ищет рядом с файлом, `"@lib/tween"` - через
псевдоним из `.luaurc` в корне проекта.

```luau
local tween = {}

function tween.smooth( t: number ): number
    local x = math.clamp( t, 0, 1 )
    return x * x * ( 3 - 2 * x )
end

return tween
```

## Отладка

- `print( ... )` пишет в панель Log.
- `debug_draw.line`, `debug_draw.box` и `debug_draw.sphere` рисуют на один кадр,
  поэтому их зовут из `on_update`.
- Пока игра идёт, инспектор показывает `self` выбранной сущности.
- Всё, что скрипт видит от движка, движок пишет в `.bubble/bubble.d.luau`
  проекта. Его понимает luau-lsp, и в редакторе кода работают подсказки.
