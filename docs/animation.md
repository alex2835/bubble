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
играет один раз. `"speed"` - число или имя параметра.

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
| Ноги скользят | точки `blend` не совпадают с настоящей скоростью клипов |

Падение персонажа телом - это [рэгдолл](physics.md#рецепт-рэгдолл).
