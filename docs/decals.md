# Декали: пятна, разметка, следы

Декаль - материал, который ложится поверх уже готовых поверхностей: краска на
стене, стрелка на дороге, след от пули, плакат, светящийся знак. Модель под ней
менять не нужно. Освещается она так же, как поверхность, на которой лежит.

Все поля - в [справочнике](components.md#rendering).

## Первая декаль

1. Нужна картинка с прозрачным фоном: `.png`. Прозрачное поверхность не меняет.
2. Создайте материал и поставьте картинку в `base_color_map`:

   ```json mat
   { "version": 1, "params": { "base_color": [1, 1, 1, 1], "roughness": 0.8 } }
   ```

   Ставить материалу `transparent` не нужно, декаль берёт прозрачность сама.
3. Добавьте сущность с `transform` и `decal`, поставьте материал в `decal.material`.
4. Декаль светит, как проектор, вдоль своей **-Z**. Чтобы она легла на пол,
   поверните сущность на -90° вокруг X. В редакторе у выбранной декали видна
   коробка и стрелка, куда она направлена.
5. Подвиньте коробку так, чтобы поверхность проходила через неё.

- `decal.size` - ширина, высота и глубина коробки в метрах. Глубину берите
  небольшую, 0.3-0.5: всё, что в коробку не попало, остаётся чистым.
- `decal.tint` - цвет, на который умножается материал. Белую картинку так можно
  красить в любой цвет, а прозрачность цвета делает декаль бледнее.
- `decal.angle` - насколько поверхность может быть повёрнута от декали. При 70°
  пятно на полу не тянется полосами по бокам ящиков. Чтобы краска стекала и по
  бокам, поставьте 120°.
- `decal.order` - какая из двух декалей лежит сверху: та, у которой больше.

## На что она ложится

На непрозрачные модели. Стекло, частицы и интерфейс её не берут, модели со
скелетом тоже: пятно на полу не переползает на персонажа, который по нему идёт.
Чтобы декаль не ложилась на какую-то обычную модель, выключите у той
`model.takes_decals`.

Чтобы декаль двигалась вместе с предметом, сделайте её ребёнком этого предмета.

## Рецепт: след там, куда попал луч

Префаб `hole` - сущность с `transform` и `decal`. Скрипт ставит его туда, куда
попал выстрел, и поворачивает по поверхности:

```luau
local P = props { hole = asset( "prefabs/hole.prefab" ), reach = 50 }
type Self = typeof( P ) & { entity: entity }

-- Углы декали, лежащей на поверхности с такой нормалью.
local function lying_on( normal: vector, roll: number ): vector
    return vector.create( -math.asin( normal.y ), math.atan2( normal.x, normal.z ), roll )
end

function on_update( self: Self, dt: number )
    if not input.pressed( "action" ) then
        return
    end
    local from = self.entity.transform.position
    local yaw = self.entity.transform.rotation.y
    local ahead = vector.create( -math.sin( yaw ), 0, -math.cos( yaw ) )
    local hit = physics.raycast( from, from + ahead * self.reach )
    if hit then
        local hole = spawn( self.hole, nil, hit.point )
        hole.transform.rotation = lying_on( hit.normal, math.random() * math.pi * 2 )
    end
end
```

Случайный поворот нужен, чтобы одинаковые следы не выглядели одинаково.

## Рецепт: пятно, которое исчезает

```luau
local P = props { stays = 10, fades = 2 }
local L = locals { l_time = 0 }
type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_update( self: Self, dt: number )
    self.l_time += dt
    local left = 1 - math.max( self.l_time - self.stays, 0 ) / self.fades
    if left <= 0 then
        self.entity:destroy()
        return
    end
    local tint = self.entity.decal.tint
    self.entity.decal.tint = color( tint.r, tint.g, tint.b, left )
end
```

Каждая декаль рисует модель под собой ещё раз, но только на своём кусочке экрана.
Десятки декалей обходятся дёшево, а следы от выстрелов лучше со временем убирать.

## Рецепт: светящийся знак

Чёрный цвет с картинкой-маской и `emissive`. Ореол даёт `post_process.bloom`:

```json mat
{ "version": 1, "params": { "base_color": [0, 0, 0, 1], "emissive": [0.2, 1, 0.75], "emissive_strength": 5 } }
```

## Если что-то не так

| Что видно | Почему |
| --- | --- |
| Декали нет | не выбран материал, поверхность вне коробки, или -Z смотрит в другую сторону |
| Декаль тянется полосами | поверхность почти вдоль неё: уменьшите `decal.angle` |
| Квадрат вместо пятна | у картинки нет прозрачного фона |
| Тёмная кайма вдали | под прозрачным в картинке чёрный цвет: закрасьте его цветом пятна |
| Пятно ложится на лишнее | уменьшите глубину в `decal.size` или выключите `model.takes_decals` |
