# Анимация

Модель со скелетом импортируется вместе со своими клипами. Какой клип играет
сейчас, решает **граф анимаций**, файл `.anim`, а скрипт сообщает ему только
факты: скорость, стоит ли на земле, что ударили.

```
player            transform, model, animator, script
```

В `model.asset` - модель, в `animator.graph` - граф. Клипы берутся из той же
модели.

## Рецепт: стоит, идёт, бежит, прыгает

1. **New Animation Graph** в панели Assets, двойной щелчок открывает холст.
2. Выберите на панели справа параметры, на холсте - состояния, и соедините их
   переходами. Рядом с холстом граф играет на модели, параметры можно крутить
   руками.
3. Поставьте граф в `animator.graph`.

Тот же граф текстом:

```json anim
{
  "parameters": { "speed": 0, "grounded": true, "hit": "trigger" },
  "entry": "locomotion",
  "states": {
    "locomotion": { "blend": { "param": "speed", "points": [ ["idle", 0], ["walk", 1.5], ["run", 4] ] } },
    "airborne": { "clip": "fall" },
    "hit": { "clip": "hit", "loop": false }
  },
  "transitions": [
    { "from": "locomotion", "to": "airborne", "when": "!grounded", "duration": 0.15, "interrupt": true },
    { "from": "airborne", "to": "locomotion", "when": "grounded", "duration": 0.15, "interrupt": true },
    { "from": "locomotion", "to": "hit", "when": "hit", "duration": 0.05 },
    { "from": "hit", "to": "return", "exit_time": 0.9, "duration": 0.25 }
  ]
}
```

И скрипт к нему:

```luau
type Self = { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local body = self.entity.character_controller
    local velocity = body.velocity
    local animator = self.entity.animator
    animator:set( "speed", vector.magnitude( vector.create( velocity.x, 0, velocity.z ) ) )
    animator:set( "grounded", body.on_ground )
    if input.pressed( "action" ) then
        animator:trigger( "hit" )
    end
end
```

## Из чего состоит граф

**Параметры** бывают трёх видов: число, `true`/`false` и `"trigger"`. Триггер
срабатывает один раз и сам сбрасывается.

**Состояние** играет один клип (`clip`) или смесь клипов по числу (`blend`): при
скорости 0.75 персонаж наполовину стоит, наполовину идёт. `"loop": false` - клип
играет один раз. `"speed"` - число или имя параметра. `"start"` - с какой доли клипа
начать: прыжок без приседания перед ним, если персонаж отрывается от земли сразу.

**Переход** срабатывает, когда выполнены все его условия:

| Поле | Что значит |
| --- | --- |
| `from` | откуда; `"*"` - из любого состояния |
| `to` | куда; `"return"` - туда, откуда пришли |
| `when` | `"grounded"`, `"!grounded"`, `"speed > 3"` или список, тогда нужны все |
| `exit_time` | ждать доли клипа: 0.9 - почти до конца |
| `duration` | сколько секунд поза перетекает |
| `interrupt` | может сработать, пока идёт предыдущее перетекание |

Проверяются сначала переходы из `"*"`, потом из текущего состояния, по порядку в
файле.

## Рецепт: звук шагов

В графе отметьте моменты клипа, долями от его длины:

```json anim
{
  "parameters": {},
  "entry": "walk",
  "states": { "walk": { "clip": "walk" } },
  "transitions": [],
  "events": { "walk": [ [0.25, "step"], [0.75, "step"] ] }
}
```

Скрипт на той же сущности их слышит:

```luau
local P = props { step = asset( "sounds/step.mp3" ) }
type Self = typeof( P ) & { entity: entity }

function on_animation_event( self: Self, name: string )
    if name == "step" then
        audio.play_sound_at( self.step, self.entity.transform.position, 0.5 )
    end
end
```

Так же отмечают кадр, на котором меч попадает.

## Рецепт: меч в руке

```
player            transform, model, animator
    sword         transform, model, bone_attachment (bone = RightHand)
```

`bone_attachment` ставят на **прямого ребёнка** сущности с анимацией. Его
`transform` теперь считается от кости: им меч поворачивают в ладони.

## Рецепт: ступни на земле, голова за целью, наклон

Клип снят на ровном полу и не знает, что вокруг. Три компонента ставят рядом с
`animator`, каждый работает сам по себе:

```
player            transform, character_controller, script
    body          transform, model, animator, foot_ik, look_at, lean
```

**`foot_ik`** ставит каждую ступню на то, что под ней: склон, ступеньку, камень. Таз
опускается за нижней ногой. В прыжке ноги остаются как в клипе: это видно по
`character_controller` сущности или её родителя. Землёй считаются коллайдеры.

- `foot_ik.reach` - насколько выше и ниже себя искать землю. Возьмите чуть больше
  `character_controller.step_height`.
- `foot_ik.left` и `foot_ik.right` - имена костей ступней. По умолчанию как у Mixamo.
- `foot_ik.ignores` - слои `collision.layer`, которые не земля. Нужен, если коллайдер
  висит на самом персонаже: иначе он встанет на себя.

**`look_at`** поворачивает голову к другой сущности, шея и спина помогают. Когда цель
сзади, голова возвращается.

| Куда смотреть | `look_at.target` | `look_at.offset` |
| --- | --- | --- |
| в глаза другому персонажу | он сам | 0, 1.6, 0 |
| туда же, куда камера | камера | 0, 0, -20 |

Скрипт меняет цель как обычное поле, а отпускает голову через `look_at.weight`:

```luau
type Self = { entity: entity }

function on_trigger_enter( self: Self, other: entity )
    self.entity.look_at.target = other
    self.entity.look_at.weight = 1
end

function on_trigger_exit( self: Self, other: entity )
    self.entity.look_at.weight = 0
end
```

**`lean`** наклоняет тело вперёд на старте, назад на остановке и внутрь поворота.
Скорость он берёт из движения сущности, настраивать ничего не нужно. Сколько -
`lean.amount`, не больше `lean.limit`.

Все три правят только картинку: на игру они не влияют.

## Рецепт: бежит и бьёт

Чтобы ноги делали одно, а руки другое, добавьте в граф **слой**:

```json anim
{
  "parameters": { "speed": 0, "attack": "trigger" },
  "entry": "locomotion",
  "states": { "locomotion": { "blend": { "param": "speed", "points": [ ["idle", 0], ["run", 4] ] } } },
  "layers": {
    "arms": {
      "mask": { "Spine1": 0.4, "Spine2": 1 },
      "entry": "none",
      "states": { "none": {}, "swing": { "clip": "sword", "loop": false } },
      "transitions": [
        { "from": "none", "to": "swing", "when": "attack", "duration": 0.08 },
        { "from": "swing", "to": "none", "exit_time": 0.85, "duration": 0.25 }
      ]
    }
  }
}
```

У слоя свои состояния и переходы, а параметры и события общие с телом. Пока слой в
состоянии без клипа, видно то, что под ним.

| Поле слоя | Что значит |
| --- | --- |
| `mask` | какие кости берёт слой: кость и всё, что на ней висит. Число - доля, 0 - не трогать. Без маски - всё тело |
| `weight` | сила слоя: число или имя параметра |
| `additive` | не заменять позу, а прибавить к ней то, насколько клип ушёл от своего первого кадра |

Мягче всего стык получается, если нижней кости спины дать 0.3-0.5, а следующей 1.

`additive` годится для того, что бывает поверх чего угодно: вздрогнул от удара,
качнулся, дышит. Клип должен начинаться со спокойной позы.

В каком состоянии слой, скрипт узнаёт так: `animator:layer_state( "arms" )`.

Слои пока пишут в файле: редактор графов их сохраняет, но не показывает.

## Рецепт: лицом к цели, шагом в любую сторону

Смеси по одному числу хватает, пока персонаж идёт туда, куда смотрит. Когда он целится
или кружит вокруг врага, чисел два: вбок и вперёд. Второе называют в `"param_y"`, и у
каждой точки тогда два значения - с какой скоростью идут ноги в этом клипе:

```json anim
{
  "parameters": { "side": 0, "ahead": 0 },
  "states": {
    "focused": { "blend": { "param": "side", "param_y": "ahead", "points": [
      ["idle", 0, 0],
      ["walk", 0, 1.3], ["walk_back", 0, -1.3],
      ["walk_left", 0.8, 0], ["walk_right", -0.8, 0]
    ] } }
  }
}
```

Скрипт переводит скорость в стороны самого тела. Модель смотрит вдоль +Z, лево у неё +X:

```luau
type Self = { entity: entity }

function on_update( self: Self )
    local player = self.entity.parent
    if not player then
        return
    end
    local velocity = player.character_controller.velocity
    local yaw = self.entity.transform.rotation.y
    self.entity.animator:set( "ahead", velocity.x * math.sin( yaw ) + velocity.z * math.cos( yaw ) )
    self.entity.animator:set( "side", velocity.x * math.cos( yaw ) - velocity.z * math.sin( yaw ) )
end
```

Клипы одной смеси идут в ногу: в начале каждого впереди должна быть одна и та же
ступня. Точка `0, 0` нужна почти всегда, иначе стоя он будет перебирать ногами.

## Рецепт: руки на предмете, на руле, на краю стены

**`limb_ik`** ставят на сущность под анимированной - ребёнка или глубже. Кость
`limb_ik.bone` приходит туда, где стоит эта сущность, а два сустава над ней сгибаются:
локоть назад, колено вперёд.

```
body                  transform, model, animator
    crate             transform, model, script
        left_hand     transform, limb_ik (bone = LeftHand)
        right_hand    transform, limb_ik (bone = RightHand)
```

Ящик движется, и руки за ним. Точно так же держат руль, вторую рукоять меча
(`bone_attachment` на мече, `limb_ik` на его ребёнке) или край стены.

- `limb_ik.weight` - насколько: 0 оставляет клип. Меняйте его плавно, за 0.1-0.2
  секунды, иначе рука прыгнет.
- `limb_ik.turn` - повернуть кисть так же, как повёрнута сущность.
- Слишком далёкую точку рука не достанет, а только вытянется к ней.

Край стены находит скрипт: луч вперёд у колена - стена, луч вниз за ней - её верх. Пока
играет клип подъёма, скрипт сам ведёт персонажа вверх и вперёд, а `limb_ik` держит кисти
на краю. Готовый пример - `scripts/lib/ledge.luau` и `scripts/man_walk.luau` в песочнице.

## Рецепт: серия ударов

Следующий удар начинается, когда прошлый доиграл **и** его попросили: `when` и
`exit_time` в одном переходе. Не попросили - рука опускается:

```json anim
{
  "parameters": { "slash": "trigger" },
  "entry": "idle",
  "states": {
    "idle": { "clip": "idle" },
    "first": { "clip": "slash_a", "loop": false },
    "second": { "clip": "slash_b", "loop": false }
  },
  "transitions": [
    { "from": "idle", "to": "first", "when": "slash", "duration": 0.08 },
    { "from": "first", "to": "second", "when": "slash", "exit_time": 1, "duration": 0.05 },
    { "from": "first", "to": "idle", "exit_time": 1, "duration": 0.2 },
    { "from": "second", "to": "idle", "exit_time": 1, "duration": 0.2 }
  ],
  "events": { "slash_a": [ [0.6, "cut"] ], "slash_b": [ [0.5, "cut"] ] }
}
```

Порядок важен: переход с `when` стоит раньше того, что без него. Попадание считают в
`on_animation_event` по событию `cut`, а не по нажатию кнопки.

## Рецепт: тело поддаётся удару

`flinch` ставят рядом с `animator`. Клипов не нужно: тело гнётся там, куда
попали, в ту сторону, куда били, и возвращается, а анимация идёт дальше.

```luau
type Self = { entity: entity }

function on_start( self: Self )
    on( "blow", function( self: Self, at: vector, impulse: vector )
        self.entity.flinch:hit( at, impulse )
    end )
end
```

Точка и импульс - в мире, импульс в ньютон-секундах: 40 - толчок, 100 - хороший
удар. С `foot_ik` таз тоже уходит, а ступни остаются на месте. Сильнее или
слабее - `flinch.amount`, дольше - `flinch.time`, предел на сустав -
`flinch.limit`. Удар, от которого падают, - это
[рэгдолл](physics.md#рецепт-упал-и-встал).

## Рецепт: плащ, хвост, волосы

Кости, которые качаются сами: `spring_bones` на сущность с `model`, в
`spring_bones.bones` - первая кость каждой цепочки, всё под ней качается тоже.
Аниматор не обязателен. Плащ отдельной моделью вешают ребёнком на персонажа:

1. Модель плаща со скелетом: несколько цепочек костей сверху вниз, без клипов.
2. На сущность - `model`, `bone_attachment` с костью спины и `spring_bones`.
3. В `spring_bones.bones` - верхние кости цепочек.

| Хочется | Что менять |
| --- | --- |
| плащ, ткань | `spring_bones.stiffness` 0-0.05, `spring_bones.damping` 0.1 |
| хвост, косичка, антенна | `spring_bones.stiffness` 0.2-0.5, `spring_bones.gravity` 0.5 |
| не взлетает на бегу | меньше `spring_bones.damping`: воздух держит слабее |
| не слушает ветер | `spring_bones.wind` 0 |
| не проходит сквозь тело | больше `spring_bones.radius` |
| не складывается пополам | меньше `spring_bones.limit` |

Ткань не входит в тело того, на ком висит, и в землю под ним; других предметов
она не замечает. Всё это только для глаз: на физику качание не влияет.

## Рецепт: движение от самой анимации

Обычно клип ходьбы играет на месте, а сущность двигает скрипт. Если шаг должен
точно совпадать с анимацией, пусть скорость даёт она:

1. Щёлкните файл модели в Assets и в настройке импорта `root_motion` укажите
   кость, которая едет в клипах: обычно это таз, `Hips`.
2. У состояния в графе включите `"root_motion": true`.
3. Двигайте сущность скриптом:

```luau
type Self = { entity: entity }

function on_update( self: Self, dt: number )
    local animator = self.entity.animator
    local transform = self.entity.transform
    transform.rotation += vector.create( 0, animator.root_turn * dt, 0 )
    transform.position += animator.root_velocity * dt
end
```

Персонажу с `character_controller` вместо этого отдайте `animator.root_velocity`
в `character_controller.velocity`, прибавив гравитацию.

## Если что-то не так

| Что видно | Почему |
| --- | --- |
| Поза не двигается | не задан `animator.graph`, или в модели нет клипа с таким именем: смотрите Log |
| Персонаж уезжает и прыгает назад | клип едет сам: задайте `root_motion` в настройках импорта |
| Удар срабатывает не всегда | переход не успел: поставьте ему `"interrupt": true` |
| Персонаж с `foot_ik` поджал ноги и висит | он стоит на своём же коллайдере: добавьте его слой в `foot_ik.ignores` |
| Удар слоем крутит всё тело | маска начинается слишком низко: берите кости спины, а не таз |
| Плащ просвечивает | он вплотную к телу: больше `spring_bones.radius` |
| Ноги скользят | точки `blend` не совпадают с настоящей скоростью клипов |

Падение персонажа телом - это [рэгдолл](physics.md#рецепт-рэгдолл).
