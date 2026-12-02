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

## Versión mejorada

Mi primer prompt funcionó, pero dejaba cosas sin decir: de dónde sale cada
columna, qué hacer si el daemon no está corriendo, cómo leer el historial
cifrado… Con lo que aprendí del programa, así lo escribiría ahora, más
específico:

```markdown
# Context
- Vigía es un daemon de Linux escrito en C11 (gcc, make, libsodium). No usa
  internet.
- El daemon (`vigiad`) mide cada 5 segundos 13 valores leyendo archivos del
  kernel en /proc y /sys: uso de CPU, RAM, swap, temperatura, presión (PSI)
  de CPU, memoria y disco, latencia, throttling, actividad de swap, espacio
  y latencia del disco. Eso lo hace `src/collect.c`.
- La primera hora calibra: aprende el promedio (μ) y la desviación (σ) de
  cada valor. Después compara cada medición contra eso con z = (x − μ) / σ,
  las junta en un índice con pesos y avisa si pasa su límite.
- `src/procs.c` mide cuánto CPU y RAM usa cada programa (agrupado por
  nombre).
- El daemon guarda cada medición CIFRADA en /var/lib/vigiad/history.vgl con
  mi llave pública. Solo se descifra con mi contraseña (`src/cli/history.c`,
  función read_history). También escribe un archivo `status` sin cifrar con
  el estado actual (normal / alerta), el índice, el límite y el método.
- Los formatos compartidos (columnas del CSV, nombres de archivos, el
  archivo status) están en `src/record.h`.
- La herramienta para el usuario es `vigia`, con un archivo por comando en
  `src/cli/` (main.c decide qué comando correr). Los colores y el formato de
  la terminal están en `src/cli/ui.c`.

# Tasks
- Agregar el comando `vigia top [-l segundos]` en `src/cli/top.c` y
  registrarlo en `src/cli/main.c`.
  - Sin `-l`: muestra la tabla una vez.
  - Con `-l N`: limpia la pantalla y la vuelve a dibujar cada N segundos
    hasta Ctrl+C.
- La tabla tiene 4 partes:
  1. **Encabezado** (del archivo status): si vigiad está activo, el método,
     cuántas alertas lleva, la fecha, el estado (NORMAL, SLOWER,
     BETTER o CALIBRATING), el índice contra su límite ("7.46 / 2.55") y el tiempo
     promedio de arranque (de boots.csv).
  2. **Mediciones**: una fila para uso de CPU, presión de CPU, uso de RAM,
     presión de memoria, presión de disco, temperatura, latencia y espacio
     en disco. Columnas:
     - Now: medido en ese momento con `collect.c`.
     - Today, Yesterday, Last week: promedios del historial descifrado
       (hoy = desde las 00:00, ayer = el día anterior, semana pasada = los 7
       días antes de hoy). Pedir la contraseña una sola vez al iniciar.
     - Normal: el μ de la calibración, que viene en el historial.
     - Cada valor con color según su z: verde si es normal, amarillo o rojo
       si se aleja.
  3. **Procesos**: los 5 programas que más CPU usan ahora, con su CPU % y
     su RAM en MB (con `procs.c`).
  4. **Nuevo en los últimos 7 días**: programas que aparecieron por primera
     vez en el historial y paquetes instalados o actualizados (log de
     pacman).

# Output
- Una tabla de 80 columnas con bordes `+`, `-` y `|`, como `nvidia-smi`:

  +--------------------------+--------------------------+------------------------+
  | VIGIA   vigiad: active   method: weights   alerts: 1        2026-11-30 01:24 |
  +--------------------------+--------------------------+------------------------+
  | State   SLOWER           | Index   7.46 / 2.55      | Boot avg  60.8 s (43)  |
  +--------------------------+--------------------------+------------------------+
  | Metric                   Now      Today  Yesterday  Last week     Normal     |
  | CPU usage            100.0 %     17.3 %          -          -      2.5 %     |
  | ...                                                                          |
  +------------------------------------------------------------------------------+
  | Processes                                               CPU %        RAM MB  |
  |  loadgen                                               1549.7             2  |
  +------------------------------------------------------------------------------+

- Si falta un dato (no hay historial de ayer, el sensor no existe), poner
  "-" en lugar de un número inventado.

# Considerations
- DRY: no copiar código. Medir con `collect.c` y `procs.c` (los mismos que
  usa el daemon), leer el historial con `read_history` y usar los formatos
  de `record.h` y los colores de `ui.c`.
- Funciones pequeñas y sencillas: una para cada parte de la tabla
  (encabezado, mediciones, procesos, nuevo) y una que las llama en orden.
- Al inicio del archivo, una nota que diga de dónde sale cada parte de la
  tabla. Separar el archivo en secciones con comentarios.
- No cambiar el daemon ni el formato del historial.
- Sin librerías nuevas: solo C estándar, POSIX y libsodium.
- Sin colores si la salida no es una terminal o si existe la variable
  NO_COLOR.
- El uso de CPU se mide en un intervalo: tomar una lectura, esperar 1
  segundo y luego dibujar.
- Si vigiad no está corriendo, mostrarlo en el encabezado.
- Debe compilar sin advertencias con -std=c11 -Wall -Wextra -Werror.
```

Qué cambió respecto al primero:

| Primer prompt | Versión mejorada |
|---|---|
| "midiendo los servicios del sistema" | Dice exactamente qué 13 valores mide y qué archivo lo hace. |
| No decía cómo leer los datos viejos | Explica que el historial está cifrado y qué función lo lee. |
| "hoy, ayer, la otra semana y promedio" | Define cada periodo y de dónde sale "Normal". |
| "estilo similar a nvidia-smi" | Pone un ejemplo de cómo se debe ver la tabla. |
| "DRY Code" | Dice qué archivos reutilizar para no repetir. |
| — | Qué hacer si falta un dato o si el daemon no está corriendo. |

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
