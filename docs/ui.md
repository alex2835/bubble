# Интерфейс

Интерфейс собирают из сущностей, как и всё остальное:

- `ui_canvas` - холст: на экране или в мире;
- под ним сущности с `ui_rect` - прямоугольники;
- на них `ui_image` (картинка или цвет), `ui_text`, `ui_button`, `ui_toggle`,
  `ui_slider`.

Холст на экране всегда `ui_canvas.height` пикселей в высоту, какое бы ни было
окно, поэтому размеры задают один раз. Ширина зависит от формы окна.

Все поля - в [справочнике](components.md#ui).

## Как раскладываются элементы

Раскладка - flexbox. Дети идут друг за другом по `ui_rect.direction`: `column`
сверху вниз, `row` слева направо.

| Хочется | Как |
| --- | --- |
| отступ внутри рамки | `padding` у родителя |
| промежуток между детьми | `gap` у родителя |
| по центру вдоль направления | `justify` = `center` |
| по центру поперёк | `align` = `center` |
| занять всё оставшееся | `grow` = 1 |
| половина родителя | `width` = `50%` |
| прижать к углу | `position` = `absolute`, затем `top` и `right` = `16` |
| растянуть на весь холст | `position` = `absolute`, все четыре стороны = `0` |
| спрятать | выключить `visible`: место освободится |

Длина - это текст: `auto`, `120` (пиксели) или `50%`.

## Рецепт: счётчик в углу

```
hud               ui_canvas (navigation выкл)
    coins         ui_rect (absolute, left 16, top 16), ui_text, script
```

В `ui_text.font` поставьте файл `.ttf` или `.otf` из проекта: без шрифта текста
не видно. `ui_canvas.navigation` у HUD выключают, чтобы стрелки остались игре.

```luau
type Self = { entity: entity }

function on_start( self: Self )
    on( "coins_changed", function( self: Self, coins: number )
        self.entity.ui_text.text = string.format( "Монеты: %d", coins )
    end )
end
```

Если игра на нескольких языках, вместо `ui_text.text` заполняют `ui_text.key`:
[Локализация](localization.md).

## Рецепт: полоска здоровья

```
bar               ui_rect (width 200, height 16), ui_image (тёмный цвет)
    fill          ui_rect (width 100%, height 16), ui_image (красный), script
```

```luau
type Self = { entity: entity }

function on_start( self: Self )
    on( "health", function( self: Self, share: number )
        self.entity.ui_rect.width = string.format( "%d%%", math.floor( math.clamp( share, 0, 1 ) * 100 ) )
    end )
end
```

## Рецепт: меню паузы

```
menu              ui_canvas (order 10), script (меню)
    panel         ui_rect (absolute, все стороны 0, justify center, align center, visible выкл),
                  ui_image (чёрный, прозрачность 0.6)
        resume    ui_rect (width 240, height 48), ui_image, ui_button, script (кнопка)
            label ui_rect, ui_text
        quit      то же
```

Кнопка подкрашивает `ui_image` **своей** сущности и зовёт `on_click` **своего**
скрипта, поэтому все три компонента и скрипт стоят на одной сущности. Скрипт у
всех кнопок один, различается настройка:

```luau
local P = props { action = "resume" }
type Self = typeof( P ) & { entity: entity }

function on_click( self: Self )
    emit( "menu", self.action )
end
```

Скрипт на холсте открывает меню и слушает кнопки:

```luau
type Self = { entity: entity }

local function show( self: Self, shown: boolean )
    local panel = self.entity:child( "panel" )
    if not panel then
        return
    end
    panel.ui_rect.visible = shown
    game.pause( shown )
    game.lock_cursor( not shown )
    -- Чтобы меню сразу слушалось стрелок и геймпада.
    ui.focus( if shown then panel:child( "resume" ) else nil )
end

function on_start( self: Self )
    on( "menu", function( self: Self, action: string )
        if action == "resume" then
            show( self, false )
        elseif action == "quit" then
            game.quit()
        end
    end )
end

function on_update( self: Self, dt: number )
    if input.pressed( "menu" ) then
        show( self, not game.paused() )
    end
end
```

## Рецепт: громкость ползунком

`ui_rect`, `ui_image` (дорожка), `ui_slider` и скрипт на одной сущности:

```luau
local P = props { bus = "music" }
type Self = typeof( P ) & { entity: entity }

function on_start( self: Self )
    local value = settings.get( "volume_" .. self.bus )
    if type( value ) == "number" then
        self.entity.ui_slider.value = value
    end
end

function on_change( self: Self, value: number | boolean | string )
    if type( value ) == "number" then
        settings.set( "volume_" .. self.bus, value )
    end
end
```

Выбор игрока движок запомнит сам. Остальное для экрана настроек - качество, полный
экран, свои клавиши - в [Настройках игрока](settings.md).

Шины: `master`, `music`, `sfx`, `ui`, `voice`. `ui_toggle` зовёт тот же
`on_change`, но с `true` или `false`.

## Рецепт: поле для текста

`ui_input` на одной сущности с `ui_text`: набранное лежит в `ui_text.text`, там же
его можно прочитать и задать заранее. `ui_input.placeholder` - бледная подсказка, пока
пусто, `ui_input.most_letters` - сколько букв влезет. `ui_image` рядом - фон поля.

```luau
type Self = { entity: entity }

function on_change( self: Self, value: number | boolean | string )
    print( "сейчас набрано " .. tostring( value ) )
end

function on_submit( self: Self, text: string )
    print( "нажат Enter: " .. text )
end
```

Поле получает буквы, когда по нему щёлкнули или дошли до него стрелками. Работают
стрелки, Home, End, Backspace, Delete, вставка по Ctrl+V; Enter заканчивает ввод,
Escape просто уходит из поля. Пока в поле пишут, действия игры клавиш не слышат.

## Рецепт: табличка над предметом

Включите `ui_canvas.world`: холст станет плоскостью в мире, на месте своей
сущности. `width` и `height` - размер в пикселях, `ui_canvas.pixels_per_unit` -
сколько их в метре. Холст 400 на 100 при 200 пикселях на метр - табличка
2 на 0.5 метра. Чем больше пикселей на метр, тем мельче текст.

## Рамка, которая не растягивает углы

`ui_image.slice` - сколько пикселей картинки занимает угол. Углы останутся как
есть, растянутся только стороны и середина.

## Если что-то не так

| Что видно | Почему |
| --- | --- |
| Элемента нет | у него нет `ui_rect`, или он не под холстом, или `visible` выключен у родителя |
| Текста нет | не задан `ui_text.font` |
| Кнопка не нажимается | скрипт с `on_click` на другой сущности, или курсор захвачен: `game.lock_cursor( false )` |
| Клик по меню стреляет в игре | под курсором нет `ui_image` панели: клик мимо неё достаётся игре |
| Стрелки двигают кнопки, а не игрока | у HUD включён `ui_canvas.navigation` |
| Меню под HUD | увеличьте `ui_canvas.order` |
