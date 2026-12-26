# Настройки игрока

Полный экран, качество картинки, громкость, чувствительность мыши и клавиши.
Движок сам их применяет, сам запоминает и сам возвращает при следующем запуске, на
любом уровне. От игры нужен только экран, где игрок их меняет.

Хранятся они в `settings.json` рядом с сохранениями игры: в Windows это
`%APPDATA%\bubble\<имя игры>`. В файле только то, что игрок изменил. Если файл
удалить, всё станет как было.

## Какие есть

| Имя | Значение | По умолчанию | Что делает |
| --- | --- | --- | --- |
| `language` | `auto` и языки игры: `ru`, `en` | `auto` | [язык текстов](localization.md); `auto` - как в системе |
| `fullscreen` | `true`, `false` | `false` | игра на весь экран |
| `vsync` | `true`, `false` | `true` | кадры ждут монитор: картинка не рвётся, видеокарта не греется зря |
| `render_scale` | от 0.5 до 1.5 | 1 | чёткость: во сколько раз сцена рисуется крупнее окна. Меньше 1 - быстрее и мыльнее. Интерфейс всегда чёткий |
| `shadows` | `off`, `low`, `medium`, `high` | `high` | размер карт теней и сколько ламп их отбрасывает |
| `grass` | `low`, `medium`, `high` | `high` | сколько [травы](grass.md): меньше - травинок меньше, но они шире |
| `antialiasing` | `true`, `false` | `true` | сглаживание краёв |
| `ambient_occlusion` | `true`, `false` | `true` | мягкие тени в углах, если они есть на уровне (`post_process`) |
| `light_shafts` | `true`, `false` | `true` | [лучи света в тумане](lighting.md#лучи-в-тумане), если они есть на уровне (`fog`). Без них солнце подсвечивает туман ровно, без теней, а свечения ламп нет |
| `mouse_sensitivity` | от 0.1 до 5 | 1 | множитель для движения мыши в действиях |
| `volume_master` | от 0 до 1 | 1 | общая громкость |
| `volume_music`, `volume_sfx`, `volume_ui`, `volume_voice` | от 0 до 1 | 1 | громкость своей шины |

Если игра тормозит, первыми помогают `render_scale` и `shadows`, потом
`ambient_occlusion`, `light_shafts` и `grass`.

## Из скрипта

| Вызов | Что делает |
| --- | --- |
| `settings.get( "vsync" )` | значение: `boolean`, `number` или `string` |
| `settings.set( "vsync", false )` | меняет, действует сразу; число вне пределов прижимается к ближайшему |
| `settings.choices( "shadows" )` | из чего выбирать |
| `settings.reset()` | все значения по умолчанию; клавиши остаются |
| `settings.bindings( "jump" )` | чем вызывается действие: список из `device`, `input`, `scale`, `rebindable` |
| `settings.rebind( "jump", 1 )` | ждёт нажатия и ставит его вместо первой привязки |
| `settings.rebinding()` | ждёт ли сейчас |
| `settings.reset_bindings()` | клавиши как в проекте |

Громкость игрока умножается на громкость игры. Поэтому `audio.set_bus_volume` можно
смело менять по ходу сцены, например приглушить музыку на время разговора: выбор
игрока не потеряется.

## Рецепт: переключатель

`ui_rect`, `ui_image`, `ui_toggle` и скрипт на одной сущности, под ней `label` с
`ui_text`. Скрипт один на все настройки, различается `setting`:

```luau
local P = props { setting = "vsync" }
type Self = typeof( P ) & { entity: entity }

function on_change( self: Self, value: number | boolean | string )
    settings.set( self.setting, value )
end

-- Читается каждый кадр: сброс настроек сразу виден.
function on_update( self: Self, dt: number )
    local on = settings.get( self.setting ) == true
    self.entity.ui_toggle.on = on
    local label = self.entity:child( "label" )
    if label then
        label.ui_text.text = if on then "да" else "нет"
    end
end
```

## Рецепт: ползунок

То же с `ui_slider`. Пределы задайте в сцене: `ui_slider.min`, `ui_slider.max`. Для
`render_scale` поставьте `ui_slider.step` 0.05, иначе картинка будет пересоздаваться
на каждый пиксель движения.

```luau
local P = props { setting = "volume_music" }
type Self = typeof( P ) & { entity: entity }

function on_change( self: Self, value: number | boolean | string )
    settings.set( self.setting, value )
end

function on_update( self: Self, dt: number )
    local value = settings.get( self.setting )
    if type( value ) == "number" then
        self.entity.ui_slider.value = value
    end
end
```

## Рецепт: выбор из нескольких

Кнопка, которая по щелчку берёт следующее:

```luau
type Self = { entity: entity }

function on_click( self: Self )
    local choices = settings.choices( "shadows" )
    for i, choice in choices do
        if choice == settings.get( "shadows" ) then
            settings.set( "shadows", choices[i % #choices + 1] )
            return
        end
    end
end
```

## Рецепт: своя клавиша

Кнопка с подписью: показывает клавишу, по щелчку ждёт новую.

```luau
local P = props { action = "jump", binding = 1 }
type Self = typeof( P ) & { entity: entity }

function on_click( self: Self )
    settings.rebind( self.action, self.binding )
end

function on_update( self: Self, dt: number )
    local label = self.entity:child( "label" )
    if label then
        label.ui_text.text = if settings.rebinding() then "..." else settings.bindings( self.action )[self.binding].input
    end
end
```

- Номер привязки - какой она стоит у действия в **Edit > Project Settings**, с
  единицы. У `move_x` с клавишами D и A «вправо» - первая, «влево» - вторая.
- Вместо клавиши подходит и кнопка мыши. Привязку геймпада меняют кнопкой геймпада.
- Escape отменяет. Поэтому саму Escape назначить нельзя.
- Если клавиша уже занята, действия меняются: старая клавиша достаётся тому, у кого
  новую забрали. Без клавиши никто не остаётся.
- Стики, движение мыши и зоны касания не переназначаются: у них `rebindable` ложно.
- Имена приходят как в проекте: `space`, `left_shift`, `south`. Подписи для игрока
  сделайте таблицей в скрипте.

## В редакторе

В игре, запущенной по **Ctrl+P**, действуют громкость, мышь и клавиши. Экран и
качество картинки остаются редактора: проверяйте их в готовой игре. На диск редактор
ничего не пишет, а новые клавиши живут до остановки игры.

## Свои настройки

Чего здесь нет, например сложность или язык, храните через `save` в отдельном слоте.
