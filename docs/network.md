# Игра по сети

Несколько человек на одном уровне: по локальной сети или через интернет. Один
компьютер - **сервер**, остальные к нему подключаются. Сервером может быть чей-то
обычный запуск игры (хозяин сам играет) или отдельная программа без окна.

Готовый пример - проект `deathmatch` в песочнице: перестрелка с ботами, меню со
списком игр в локальной сети, таблица счёта, выделенный сервер.

## Кто что решает

| Кто | Что его |
| --- | --- |
| Сервер | правила: здоровье, счёт, кто умер, что где появилось |
| Машина игрока | его собственный персонаж: он ходит сразу, не дожидаясь ответа сервера |
| Каждая машина сама | всё, что для глаз и ушей: частицы, звуки, следы, рэгдолл, интерфейс |

Игра без сети - это сервер с одним игроком. Поэтому писать её дважды не нужно: тот
же скрипт работает и один, и по сети. Номер игрока - число: 1 у того, кто играет на
сервере или без сети, 2 и дальше у подключившихся, 0 - сам сервер.

## Что нужно

1. Компонент `networked` на каждой сущности, которая должна быть у всех одна и та
   же. Либо она стоит в уровне, либо это корень префаба.
2. Префаб с `networked` создаёт **сервер** обычным `spawn`. У остальных он появится
   сам. Уничтожает его тоже сервер.
3. `networked.owner` - чей это персонаж. Его двигает машина этого игрока, остальные
   видят его там, где он был десятую долю секунды назад, зато без рывков. 0 -
   двигает сервер: платформа, дверь, бот.

По сети ходят место и поворот сущности с `networked` и значения её скрипта из
`synced` и `owned`. Дети, модель, частицы - нет: каждая машина показывает их сама.

Чужое тело (`rigid_body`, `character_controller`) сервер и остальные машины только
показывают, физика его не толкает, но сталкиваются с ним как обычно.

## Рецепт: игроки на уровне

На любой сущности уровня с `networked` скрипт, который каждому пришедшему создаёт
персонажа. `on_player_joined` и `on_player_left` зовутся только на сервере, и для
игрока 1 тоже:

```luau
local P = props { hero = asset( "prefabs/hero.prefab" ) }
type Self = typeof( P ) & { entity: entity }

function on_player_joined( self: Self, player: number )
    local hero = spawn( self.hero, nil, vector.create( player * 2, 1, 0 ) )
    hero.networked.owner = player
end
```

Персонажей того, кто вышел, движок уберёт сам. Ходит персонаж так же, как в игре без
сети, только слушает клавиши один хозяин:

```luau
type Self = { entity: entity }

function on_fixed_update( self: Self, dt: number )
    if not self.entity.networked.mine then
        return
    end
    local way = vector.create( input.axis( "move_x" ), 0, -input.axis( "move_z" ) )
    self.entity.character_controller.velocity = way * 5 + vector.create( 0, -5, 0 )
end
```

Анимациям чужого персонажа нужна скорость: `networked.velocity` знает её на любой
машине.

## Рецепт: здоровье

`synced` - значения, которые пишет сервер, а видят все. `on_synced` зовётся у
каждого, когда значение изменилось:

```luau
local S = synced { health = 100 }
type Self = typeof( S ) & { entity: entity }

function on_start( self: Self )
    on( "damage", function( self: Self, whom: entity, amount: number )
        if whom == self.entity and network.is_server() then
            self.health = math.max( 0, self.health - amount )
        end
    end )
end

function on_synced( self: Self, name: string )
    if name == "health" and self.health == 0 then
        print( self.entity.name .. " упал" )
    end
end
```

`owned` - то же, но пишет хозяин сущности: куда он смотрит, что держит в руках. Что
изменила не та машина, потеряется. Значения - числа, строки, `true` и `false`,
векторы, цвета, сущности и таблицы из них. Пишите в них то, что **есть сейчас**, а не
то, что случилось: промежуточные значения могут пропасть, последнее дойдёт всегда.

## Рецепт: выстрел

То, что **случилось**, передают события сети. Они доходят все и по порядку.

| Вызов | Кто услышит |
| --- | --- |
| `network.to_server( "fire", ... )` | сервер |
| `network.to_all( "fired", ... )` | все, и сам сервер тоже; звать может только он |
| `network.to_player( player, "hello", ... )` | один игрок; звать может только сервер |
| `network.on( "fire", fn )` | подписка: `fn( self, from, ... )`, где `from` - номер приславшего |

```luau
type Self = { entity: entity }

function on_start( self: Self )
    network.on( "fire", function( self: Self, from: number, who: entity, way: vector )
        -- Клиент может прислать что угодно: проверьте, что он говорит за себя.
        if who == self.entity and from == self.entity.networked.owner then
            network.to_all( "fired", self.entity, way )
        end
    end )
    network.on( "fired", function( self: Self, from: number, who: entity, way: vector )
        if who == self.entity then
            print( "вспышка, звук, трассер - на каждой машине" )
        end
    end )
end

function on_update( self: Self )
    if self.entity.networked.mine and input.pressed( "attack" ) then
        network.to_server( "fire", self.entity, self.entity.transform.position )
    end
end
```

Не верьте клиенту на слово. Сервер в `deathmatch` проверяет, чей это боец, жив ли он,
не стреляет ли чаще своего оружия и достаёт ли оно так далеко, а сам урон считает
у себя.

## Рецепт: меню

| Вызов | Что делает |
| --- | --- |
| `network.host( { name = "Игра Пети", players = 8 } )` | открывает игру для других; `false`, если порт занят |
| `network.join( "192.168.0.5" )` | подключается; порт, если он другой, через двоеточие |
| `network.leave()` | уходит или закрывает свою игру |
| `network.status()` | `"offline"`, `"hosting"`, `"joining"` или `"joined"` |
| `network.error()` | почему не вышло или чем кончилось |
| `network.search()` | игры в локальной сети; спрашивайте раз в полсекунды, список наполняется сам |
| `network.players()`, `network.ping( player )` | кто играет и сколько миллисекунд до него |

```luau
type Self = { entity: entity }

function on_start( self: Self )
    on( "pressed", function( self: Self, name: string )
        if name == "host" and not network.host( { name = "Игра" } ) then
            print( network.error() )
        elseif name == "join" then
            for _, game in network.search() do
                network.join( game.address )
                break
            end
        end
    end )
end
```

Подключившемуся уровень открывать не нужно: он попадёт на тот, где сейчас сервер, и
перейдёт вместе с ним на следующий. Уровень меняет сервер: `game.load_level`.

Когда связь пропала, игра у клиента продолжается уже без сети, `network.status()`
становится `"offline"`. Верните его в меню и покажите `network.error()`.

Поле для имени и адреса - `ui_input`, смотрите [Интерфейс](ui.md).

## Запуск из терминала

```
bubble_runner project.bubble --server --level levels/yard.scene
bubble_runner project.bubble --host
bubble_runner project.bubble --join 192.168.0.5
```

| Ключ | Что делает |
| --- | --- |
| `--server` | сервер без окна, звука и видеокарты; Ctrl+C закрывает его и прощается с игроками |
| `--host` | обычная игра, открытая для других |
| `--join адрес` | сразу подключиться |
| `--port 28700` | другой порт |
| `--players 8` | сколько человек пускать |
| `--name "Мой сервер"` | как он назовётся в списке |
| `--level путь` | начать с этого уровня вместо начального |

Собранная игра понимает те же ключи. Свой журнал её сервер пишет в
`server_log.txt` рядом с сохранениями.

Проверять удобно на одном компьютере: сервер и два окна, подключённых к
`127.0.0.1`.

## Через интернет

Сервер слушает UDP-порт 28700. Чтобы к нему попали из другой сети, этот порт нужно
открыть в брандмауэре и пробросить на роутере или запустить сервер на машине с
внешним адресом. Встроенного обхода роутеров нет.

Сообщения не шифруются, а пароля у игры нет: не посылайте в событиях ничего
секретного.

## Если что-то не так

| Что видно | Почему |
| --- | --- |
| Сущность есть только у сервера | на корне префаба нет `networked` |
| `spawn` у клиента создал то, чего не видят другие | создаёт сервер: попросите его через `network.to_server` |
| Персонаж клиента не двигается | `networked.owner` - не его номер, или скрипт не смотрит на `.mine` |
| Значение у других не меняется | оно не в `synced` или `owned`, или его пишет не та машина |
| "the server runs another game, or another version of it" | разные имя или версия в **Project Settings** |
| "nobody answers at ..." | неверный адрес или закрыт порт |
| В списке локальной сети пусто | другая подсеть, или брандмауэр не пускает; по адресу подключиться всё равно можно |
| Игра в браузере не подключается | в вебе сети нет: браузер не даёт открыть UDP |
