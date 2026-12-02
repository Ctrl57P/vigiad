# El prompt que usé

Para hacer `vigia top` le pedí ayuda a una IA con un prompt de cuatro
partes.

## La estructura

| Parte | Para qué sirve |
|---|---|
| **Context** | En qué estoy trabajando. |
| **Tasks** | Qué quiero que haga. |
| **Output** | Cómo se debe ver. |
| **Considerations** | Cómo quiero el código. |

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

- **Context:** para que sepa que ya existe el daemon y de dónde salen los
  datos.
- **Tasks:** para que no adivine qué columnas comparar.
- **Output:** un ejemplo conocido (`nvidia-smi`) se explica más fácil.
- **Considerations:** quería código que yo pudiera entender y mantener.

## Lo que salió

El comando quedó como `vigia top` y el código está en
[`src/cli/top.c`](../src/cli/top.c). Para no repetir código, usa las mismas
funciones que el daemon (`collect.c` y `procs.c`).

```sh
./build/vigia top        # una vez
./build/vigia top -l 2   # se actualiza cada 2 segundos
```
