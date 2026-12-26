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
    -- Все дети по порядку.
    for _, child in self.entity:children() do
        print( child.name )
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

Сущности сравнивают через `==`. Ключом таблицы сущность не бывает: две ссылки на одну
и ту же дадут два разных ключа. Держите список записей с полем-сущностью и ищите в нём.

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

### Плавное движение

`tween( секунды, функция, плавность )` каждый шаг зовёт функцию и говорит ей, какая
доля пути пройдена: от 0 до 1. Последний вызов всегда ровно с 1. Сам `tween` ждёт до
конца, поэтому следующая строка выполнится уже после движения.

```luau
local P = props { lift = 2.6 }
type Self = typeof( P ) & { entity: entity }

function on_start( self: Self )
    local closed = self.entity.transform.position
    local opened = closed + vector.create( 0, self.lift, 0 )
    start( function()
        tween( 0.8, function( share: number )
            self.entity.transform.position = closed + ( opened - closed ) * share
        end )
        wait( 2 )
        tween( 0.8, function( share: number )
            self.entity.transform.position = opened + ( closed - opened ) * share
        end, "in" )
    end )
end
```

| Плавность | Как движется |
| --- | --- |
| `"in_out"` | разгоняется и тормозит; так, если не сказать другое |
| `"in"` | разгоняется: падение, уход с экрана |
| `"out"` | тормозит: появление, остановка |
| `"back"` | немного проскакивает и возвращается: кнопка, подобранный предмет |
| `"linear"` | ровно |

Так же меняют цвет, яркость лампы или размер: всё, что можно посчитать от доли.
Несколько движений сразу - несколько `start`.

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

Префаб - заготовка из сущностей, файл `.prefab`. Проще всего собрать её в уровне,
а потом щёлкнуть по ней правой кнопкой в дереве и выбрать **Create Prefab**: файл
появится в папке `prefabs`, а сама сущность станет первой его копией. Можно и
перетащить её из дерева в нужную папку панели Assets. **New Prefab** там же
создаёт пустой, двойной щелчок открывает. Поменяли префаб - поменялись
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

Созданному телу скорость можно задать сразу, той же строкой ниже. Так бросают
камень:

```luau
local P = props { stone = asset( "prefabs/stone.prefab" ), speed = 10 }
type Self = typeof( P ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    if input.pressed( "action" ) then
        local yaw = self.entity.transform.rotation.y
        local ahead = vector.create( -math.sin( yaw ), 0, -math.cos( yaw ) )
        local stone = spawn( self.stone, nil, self.entity.transform.position + ahead + vector.create( 0, 1.5, 0 ) )
        stone.rigid_body.velocity = ahead * self.speed + vector.create( 0, 4, 0 )
    end
end
```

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

Новый уровень появляется целиком: пока грузятся его модели, материалы и звуки, на
экране остаётся прежняя картинка, а время уровня не идёт. То, что скрипт создаёт в
`on_start`, тоже успевает загрузиться.

На паузе стоят физика, анимации и `on_fixed_update`, а `on_update` идёт: иначе с
паузы нечем было бы снять. `game.lock_cursor( true )` прячет курсор для камеры,
`game.quit()` закрывает игру. Полный экран, громкость и клавиши - это
[настройки игрока](settings.md): `settings.set( "fullscreen", true )`.

### Скорость времени

`game.set_time_scale( 0.25 )` замедляет весь мир вчетверо: физику, анимации, частицы,
ветер, `wait` и `tween`. 1 - обычная скорость, 0 - кадр стоит, наибольшая - 16. Шаг
остаётся той же длины и просто наступает реже, поэтому в замедлении происходит ровно
то же самое, а движение остаётся плавным.

| Что | Чьё время |
| --- | --- |
| `dt` в `on_fixed_update` и `on_update`, `wait`, `tween` | мира |
| `game.real_dt()` | настоящее: сколько секунд занял кадр |
| звук, раскладка интерфейса, меню на паузе | настоящее |

Вернуть скорость назад должен тот, кто считает настоящие секунды, иначе замедление
затянет само себя:

```luau
local L = locals { l_left = 0 }
type Self = typeof( L ) & { entity: entity }

function on_start( self: Self )
    on( "slow_down", function( self: Self, seconds: number )
        self.l_left = seconds
        game.set_time_scale( 0.25 )
    end )
end

function on_update( self: Self, dt: number )
    if self.l_left > 0 and not game.paused() then
        self.l_left -= game.real_dt()
        if self.l_left <= 0 then
            game.set_time_scale( 1 )
        end
    end
end
```

Новый уровень начинается с обычной скорости. Поворот камеры стиком умножайте на
`game.real_dt()`: рука игрока не замедляется. Сдвиг мыши умножать не нужно вовсе.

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
