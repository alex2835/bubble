# Вода

Компонент `water` - озеро, пруд, бассейн: плоская поверхность, сквозь которую
видно дно. Чем глубже, тем оно хуже видно; над водой отражается всё, что вокруг,
а ветер гонит по ней рябь.

Тела с `rigid_body` в ней всплывают или тонут, по поверхности расходятся круги,
а под водой видно настолько, насколько она прозрачна. Персонажа плавать учит
скрипт: рецепт ниже.

Все поля - в [справочнике](components.md#rendering).

## Первое озеро

1. Сделайте углубление: чашу в [террейне](terrain.md) или бассейн из кубов.
2. Создайте сущность с `transform` и `water`. Её высота - уровень воды.
3. Растяните `water.width` и `water.length` так, чтобы края ушли в берег: где
   земля выше воды, её не видно. Берег любой формы получится сам.

```
lake              transform, water
ground            transform, terrain, grass
wind              transform, wind
```

В редакторе вода отмечена каплей, у выбранной виден прямоугольник.

## Какая вода

| Что нужно | Как поставить |
| --- | --- |
| Лесное озеро | `water.clarity` 3-5, тёмно-зелёный `water.color`, `water.waves` 0.4 |
| Бассейн | `water.clarity` 20, голубой `water.color`, `water.waves` 0.2, `water.wave_size` 1, `water.foam` 0 |
| Горное озеро | `water.clarity` 12, сине-зелёный `water.color` |
| Болото | `water.clarity` 0.5, бурый `water.color`, `water.waves` 0.05, `water.foam` 0 |
| Зеркало | `water.waves` 0 |

- `water.clarity` - сколько метров воды нужно, чтобы дно пропало.
- `water.color` - цвет глубины. На мелководье виден цвет самого дна.
- `water.foam` - до какой глубины у берега лежит пена. На пологом берегу полоса
  выходит широкой: берите меньше.
- Ветер уровня [`wind`](grass.md) задаёт, куда бежит рябь, а под его порывами вода
  рябит сильнее. Без него рябь бежит сама по себе.

## Что плавает, а что тонет

`rigid_body.buoyancy` - насколько тело легче воды:

| `rigid_body.buoyancy` | Что будет |
| --- | --- |
| 0 | воды для него нет: тонет, как падает |
| 0.5 | тонет медленно |
| 1 | висит в воде, где отпустили |
| 1.6 | плавает, как дерево: две трети под водой |
| 5 | прыгает на поверхности, как мяч |

Масса не важна: тяжёлый плот плавает так же, как лёгкий. Поднимите воду -
поднимется и то, что в ней плавает. Кости ragdoll плавают сами.

## Рецепт: всплеск и круги

Скрипт на плавающем теле: упало в воду - брызги и круг. На нём же дочерняя
сущность `splash` с `particles`, у которых `particles.rate` 0.

```luau
local L = locals { l_wet = true }
type Self = typeof( L ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local at = self.entity.transform.position
    local surface = water.surface( at )
    local wet = surface ~= nil and at.y < surface
    if surface and wet and not self.l_wet then
        water.ring( vector.create( at.x, surface, at.z ), 1 )
        local drops = self.entity:child( "splash" )
        if drops then
            drops.particles:emit( 40 )
        end
    end
    self.l_wet = wet
end
```

- `water.surface( at )` - высота воды над точкой, а если над ней нет, то под
  ней; `nil` - воды тут нет.
- `water.ring( at, strength )` - круг от точки: 1 - от прыжка, 0.3 - от шага.
  Живёт три с половиной секунды, на экране их не больше 32.

## Рецепт: персонаж плавает

В скрипте с `character_controller`: пока вода выше груди, вместо тяжести -
сила, которая держит ноги на одной глубине.

```luau
local P = props { speed = 2.6, float_depth = 1.25 }
type Self = typeof( P ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local feet = self.entity.transform.position
    local surface = water.surface( feet )
    local depth = if surface then surface - feet.y else 0
    if depth < self.float_depth then
        return
    end
    local rise = if input.down( "dive" ) then -2 else math.clamp( ( depth - self.float_depth ) * 3, -1.5, 2 )
    local way = vector.create( input.axis( "move_right" ), 0, -input.axis( "move_forward" ) )
    self.entity.character_controller.velocity = way * self.speed + vector.create( 0, rise, 0 )
end
```

Целиком, с прыжком из воды и анимацией, это `scripts/man_walk.luau` проекта
`features`.

## Рецепт: вода прибывает

```luau
local P = props { rise = 1.5, seconds = 30 }
local L = locals { l_from = 0, l_time = 0 }
type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_start( self: Self )
    self.l_from = self.entity.transform.position.y
end

function on_update( self: Self, dt: number )
    self.l_time = math.min( self.l_time + dt, self.seconds )
    local at = self.entity.transform.position
    local height = self.l_from + self.rise * self.l_time / self.seconds
    self.entity.transform.position = vector.create( at.x, height, at.z )
end
```

## Сколько она стоит

На RTX 5060 Ti в окне 1280 на 720 озеро в полкадра не отличить от погрешности
замера: кадр леса с озером и без него занимает одни и те же 5 миллисекунд. Когда воды нет в кадре, она не стоит ничего.

## Чего ждать от отражений

Вода отражает то, что есть на экране, а чего на экране нет - небом. Поэтому
у краёв кадра вместо леса видно небо. То, что стоит перед водой, в ней не
отражается, а если оно закрыло дальний берег, вода берёт его цвет сбоку. Частицы, стекло и таблички в мире не отражаются.

## Чего пока нет

- Течения: вода никуда не несёт.
- Приглушённого звука под водой.
- Больших волн: поверхность плоская, рябь нарисована светом.
