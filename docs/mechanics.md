# Механики игры

Из чего складывается игра: предметы, которые можно использовать, здоровье и урон,
ящик в руках, возвращение после смерти, враг, который видит и слышит, противник,
который учится, и замедление времени. Движок даёт для этого тела, триггеры и события,
а сами механики - короткие скрипты. Готовые лежат в проекте `features` песочницы,
уровень `levels/mechanics.scene`: их можно взять в свою игру.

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

## Рецепт: куда попала пуля

`physics.raycast` находит тело, а тело персонажа - капсула вокруг него. По ней не
понять, в голову попали или в ногу, и пуля застревает в воздухе у плеча.
`model:raycast( откуда, куда )` спрашивает саму модель в той позе, в которой она
сейчас нарисована:

| Поле ответа | Что это |
| --- | --- |
| `point`, `normal` | место и поверхность в мире |
| `distance` | сколько пуля пролетела |
| `bone` | имя кости; `nil` у модели без скелета |
| `on_bone`, `on_bone_normal` | то же место в осях этой кости |

Луч мимо модели даёт `nil`: пуля прошла под рукой и летит дальше. Спрашивайте только
тех, в чьё тело луч попал: проверка перебирает треугольники модели.

```luau
local P = props { reach = prop( 60, { min = 1, tooltip = "metres" } ) }
type Self = typeof( P ) & { entity: entity }

-- Скелет с именами костей как в Mixamo.
local function zone( bone: string ): string
    if string.find( bone, "Head" ) or string.find( bone, "Neck" ) then
        return "head"
    elseif string.find( bone, "Leg" ) or string.find( bone, "Foot" ) then
        return "leg"
    elseif string.find( bone, "Arm" ) or string.find( bone, "Hand" ) then
        return "arm"
    end
    return "chest"
end

function on_start( self: Self )
    on( "fire", function( self: Self, from: vector, way: vector )
        local met = physics.raycast( from, from + way * self.reach )
        local body = if met then met.entity:find( "body" ) else nil
        if not body then
            return
        end
        local hit = body.model:raycast( from, from + way * self.reach )
        if hit then
            emit( "shot", body, zone( hit.bone or "" ), hit.point, way )
        end
    end )
end
```

`on_bone` нужен, чтобы оставить след: сущность с `bone_attachment` на кости `bone`
и `transform.position`, равным `on_bone`, останется на этом месте и поедет вместе с телом.

Готовый тир со следами, брызгами и реакцией по местам попадания - проект `range`
песочницы.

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

## Рецепт: враг, который видит и слышит

```
guard             transform, character_controller, nav_agent, collision, script guard.luau
    gaze          transform - точка, куда он смотрит
    senses        transform, script senses.luau
    target        transform, script target.luau (side "guard")
    health        transform, script health.luau
    body          transform, model, animator, look_at, script guard_body.luau
```

Чувства и поведение разделены. `senses.luau` каждый шаг говорит, кого видит и насколько
уверен, а что с этим делать, решает `guard.luau`. Поэтому те же чувства подойдут
башне, камере или собаке.

**Зрение** - это три вопроса по порядку, от дешёвого к дорогому: близко ли, в конусе ли,
и не загораживает ли что-нибудь.

```luau
local P = props {
    player = entity(),
    sight = prop( 15, { min = 0, max = 200, tooltip = "meters" } ),
    cone = prop( 0.95, { min = 0, max = 3.14, tooltip = "radians to each side" } ),
}

type Self = typeof( P ) & { entity: entity }

local function sees( self: Self ): boolean
    local eye = self.entity.transform.position + vector.create( 0, 1.6, 0 )
    local chest = self.player.transform.position + vector.create( 0, 1.1, 0 )
    local way = chest - eye
    if vector.magnitude( way ) > self.sight then
        return false
    end
    local off = math.atan2( -way.x, -way.z ) - self.entity.transform.rotation.y
    off = ( off + math.pi ) % ( 2 * math.pi ) - math.pi
    if math.abs( off ) > self.cone then
        return false
    end
    -- Персонажа луч не задевает: у character_controller нет тела.
    return physics.raycast( eye, chest ) == nil
end

function on_fixed_update( self: Self, dt: number )
    if sees( self ) then
        emit( "noticed", self.player )
    end
end
```

- Замечает он не сразу: уверенность копится от 0 до 1, вблизи за треть секунды,
  на краю зрения дольше двух. Это время игрока, чтобы спрятаться, и знак `?` над головой
  его показывает.
- Проверяются две точки, грудь и макушка: из-за ящика видна половина, и замечают вдвое
  медленнее. Присевший ниже, поэтому низкий ящик его прячет.
- Высокая трава - это триггер с `cover.luau`: того, кто в ней присел, видно только вплотную.

**Слух** - это событие `noise` с местом и радиусом. Его говорит всё, что шумит: шаги тем
дальше, чем быстрее идёшь, упавший ящик, взрыв. Отвлечь стража броском мяча не нужно
программировать отдельно, это получается само.

```luau
type Self = { entity: entity }

function on_collision( self: Self, other: entity, point: vector, normal: vector )
    emit( "noise", point, 8, nil )
end
```

**Поведение** - одно слово о том, чем он занят: `round`, `wonder`, `chase`, `strike`,
`search`. Каждый шаг выполняется функция этого слова, и только события переводят из
одного в другое.

| Занят | Что делает | Что дальше |
| --- | --- | --- |
| `round` | обходит `route` или стоит на посту | услышал или заподозрил - `wonder` |
| `wonder` | поворачивается, идёт посмотреть | уверен - `chase`, пусто - `round` |
| `chase` | зовёт своих, бежит, бьёт по очереди с другими | потерял из виду - `search` |
| `search` | осматривает `places` мест рядом с последним | никого - `round` |

- Он не знает, где игрок, а помнит, где видел его в последний раз, и бежит туда.
- Бьёт один, остальные держатся в `stands_off` метрах. Ближайшего находят вопросом
  `takes_turns`, на который отвечают все, кто бежит за той же целью.
- Удар по тому, кто не ждал, втрое сильнее: `unaware`.
- Рычаг в начале двора рисует на полу, что стражи видят. Делайте такое и у себя:
  без этого чувства не настроить.

## Рецепт: захват цели

`lock_on.luau` у игрока спрашивает `targets` и выбирает того, кто ближе к середине экрана,
не далеко и не за стеной. Дальше он только говорит `man_locks`, а слушают трое:

- камера держит цель перед собой;
- тело поворачивается к ней лицом и ходит боком и спиной, для этого в графе анимаций
  есть смешивание по двум параметрам: [Анимация](animation.md);
- ходьба замедляется.

Направление ходьбы считается от камеры, поэтому шаг вбок сам становится кругом около
врага. Резкое движение мыши берёт соседнюю цель. Захват отпускает, если цель далеко
или давно за стеной, а после её гибели берёт следующую.

Кого можно захватить и кого видит враг, решает один и тот же `target.luau`: добавьте
его ребёнком и укажите сторону в `side`.

## Рецепт: блок и парирование

`guarding.luau` - ребёнок того, кто держит меч. Он слышит `guards` (меч поднят или
опущен) и решает судьбу удара в `before_hurt`:

| Удар | Что будет |
| --- | --- |
| спереди, меч поднят давно | блок: проходит доля `leaks` |
| спереди, меч поднят меньше чем за `window` секунд до удара | парирование: урона нет, ударивший открыт |
| тяжёлый, `hit.heavy` | блок не держит |
| сбоку или сзади | как без блока |

Скрипт один на всех, поэтому правила равны: игрок, страж и мастер клинка блокируют
одинаково. Кто как стоит открытым, решает его собственный скрипт по событию `parried`.

- Меч, поднимаемый без остановки, не должен парировать сам: `tires` требует опустить его
  на время.
- Тяжёлый удар обязан быть виден заранее. У мастера меч вспыхивает красным почти
  за секунду.
- Поза блока - отдельный слой графа анимаций с маской на верх тела и клипом со
  `"speed": 0`: ноги продолжают ходить.

## Рецепт: умный противник

Уровень `levels/duel.scene`, скрипт `duelist.luau`. Его ум - это три простые вещи.

**Он помнит привычки.** Каждое действие игрока прибавляет единицу к своему счётчику, а
счётчики понемногу забываются. Поменяйте манеру боя, и он перестроится.

```luau
local L = locals { l_blows = 0, l_rolls = 0 }

type Self = typeof( L ) & { entity: entity }

function on_start( self: Self )
    on( "man_swings", function( self: Self )
        self.l_blows += 1
    end )
    on( "man_does", function( self: Self, what: string )
        if what == "roll" then
            self.l_rolls += 1
        end
    end )
end

function on_fixed_update( self: Self, dt: number )
    local kept = math.exp( -0.1 * dt )
    self.l_blows *= kept
    self.l_rolls *= kept
end
```

**Он выбирает, взвешивая.** У каждого удара есть вес, привычки его меняют, и среди весов
бросается жребий. Чаще случается подходящее, но наверняка угадать нельзя.

```luau
type Choice = { plan: string, weight: number }

local function pick( choices: { Choice } ): string
    local sum = 0
    for _, one in choices do
        sum += one.weight
    end
    local left = math.random() * sum
    for _, one in choices do
        left -= one.weight
        if left <= 0 then
            return one.plan
        end
    end
    return choices[#choices].plan
end

local function decide( rolls: number, guards: number ): string
    return pick( {
        { plan = "quick", weight = 1 },
        -- Дождётся конца кувырка.
        { plan = "held", weight = 0.1 + rolls * 0.8 },
        -- Блок его не держит.
        { plan = "heavy", weight = 0.2 + guards * 0.9 },
    } )
end

function on_start()
    print( decide( 2, 0 ) )
end
```

**Он честен.** Клавиш он не читает: слышит те же события, что и все, и отвечает через
`sees_in` секунд, как если бы увидел. Удару всегда предшествует замах, а после удара он
открыт дольше, чем нужно на один ответный.

| Игрок | Ответ |
| --- | --- |
| часто бьёт | чаще парирует и сам бьёт открывшегося |
| кувыркается от ударов | придерживает удар до конца кувырка |
| стоит за блоком | бьёт тяжело |
| парирует | сбивает ритм: придержанный и тяжёлый удар |
| держится далеко | делает выпад |
| промахнулся | бьёт сразу |

- Замах и удар - один клип с разной скоростью: у состояния `"speed": "swing"`, а скрипт
  ставит параметр маленьким, пока меч поднимается, и единицей, когда опускается. Из того же
  клипа получается придержанный удар.
- Два удара подряд по нему - и он отскакивает: иначе его можно было бы забить, не дав ответить.
- `nav_agent.move` выключен: дорогу издалека подсказывает `nav_agent.velocity`, а шаги
  вокруг игрока скрипт делает сам.
- Мысли над головой показывают, что он выбрал и почему. Рычаг у входа их прячет.

Подбирая числа, дайте подраться ботам с одной привычкой каждый. Если тот, кто только
бьёт, побеждает, противник глуп; если безупречное парирование не побеждает, он нечестен.

## Рецепт: замедление времени

Уровень `levels/slow.scene`. Скорость мира одна, а желающих её менять много: умение
игрока, удар, парирование, взрыв. Поэтому ставит её только `flow.luau`, остальные
просят событием:

```luau
function on_start()
    -- Кто просит, скорость, сколько настоящих секунд, из них на возврат.
    emit( "flow", "explosion", 0.12, 3, 1 )
end
```

Из всех просьб действует самая медленная, и каждая кончается сама. Так удар
останавливает картинку даже внутри замедления, и никто не вернёт скорость раньше
времени.

| Скрипт | Что делает |
| --- | --- |
| `flow.luau` | хранит просьбы и ставит скорость |
| `impacts.luau` | удар почти останавливает кадр на 0.04-0.13 с, парирование и победа замедляют |
| `slow_time.luau` | умение по клавише: запас в настоящих секундах, полоска, блёклая картинка |
| `shot.luau`, `turret.luau` | выстрел, от которого можно уйти; парированный летит обратно |

- Остановка на ударе должна быть короткой: дольше 0.15 с она читается как рывок.
- Замедление не делает игрока быстрее врага, медленнее становятся все. Выигрывает
  голова: больше времени увидеть и решить. Испытания для него - на реакцию.
- Выстрел сделан скриптом, а не телом физики: он проверяет стену лучом на длину шага
  и спрашивает о попадании тем же событием `blow`, что и меч. Поэтому блок, кувырок и
  здоровье поняли его без единой правки.

## Как добавить свою механику

1. Решите, кто спрашивает и кто отвечает, и назовите событие словом, понятным без кода.
2. Сделайте умение дочерней сущностью: его можно снять, и остальное продолжит работать.
3. Не обращайтесь к чужому скрипту напрямую. Если понадобились его данные, спросите
   их событием с таблицей.
