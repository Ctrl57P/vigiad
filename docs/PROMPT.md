# El prompt que usé

Para hacer la pantalla `vigia top` le pedí ayuda a una IA. Escribí el prompt
con una estructura de cuatro partes, para que entendiera bien qué quería y
no tuviera que adivinar.

## La estructura

| Parte | Para qué sirve |
|---|---|
| **Context** | Explicar en qué estoy trabajando y qué ya existe. |
| **Tasks** | Qué quiero que haga, en concreto. |
| **Output** | Cómo se debe ver el resultado. |
| **Considerations** | Reglas para el código: cómo quiero que esté escrito. |

## El prompt

```markdown
# Context
- Estoy trabajando en un daemon de linux, el daemon trabaja midiendo los servicios del sistema corriendo actualmente, utilizamos /proc y /sys para obtener los valores
- Necesito crear una interfaz para visualizar los recursos

# Tasks
- Crear en la terminal un comando directo con ejecucuion vigia-top que muestre los servicios corriendo, el nombre del programa, uptime del sistema, cpu, ram, swap temperatura y comparado con un porcentaje de hoy actual, ayer, la otra semana y promedio

# Output
- correr en la terminal con vigia-top una grafica con estilo similar a nvidia-smi

# Considerations
- Usa DRY Code, no te repitas
- Haz las funciones de la manera mas sencilla, para ser facil de mantener
- Pon nota y separacion de como funciona el codigo
```

## Por qué cada parte

- **Context:** sin esto, la IA no sabe que ya tengo un daemon ni de dónde
  salen los datos (`/proc` y `/sys`), y podría inventar otra forma de
  medir.
- **Tasks:** digo exactamente qué columnas quiero: ahora, hoy, ayer, la
  semana pasada y lo normal. Así no tiene que adivinar qué comparar.
- **Output:** con un ejemplo conocido (`nvidia-smi`) es más fácil explicar
  cómo se debe ver que describirlo con palabras.
- **Considerations:** quería código que yo pudiera entender y mantener:
  sin repetir (DRY), con funciones sencillas y con notas que expliquen
  cada parte.

## Lo que salió

El comando quedó como `vigia top` (un comando dentro de `vigia`, en lugar de
un programa aparte), y el código está en
[`src/cli/top.c`](../src/cli/top.c). Al inicio del archivo hay una nota que
dice de dónde sale cada parte de la tabla, como pedí en *Considerations*.

```sh
./build/vigia top        # una vez
./build/vigia top -l 2   # se actualiza cada 2 segundos
```

Para que no se repitiera código, `top` usa las mismas funciones que el
daemon para medir (`collect.c`) y para ver los programas (`procs.c`).
