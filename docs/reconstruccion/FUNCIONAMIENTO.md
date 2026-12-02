# Cómo funciona el código de Vigía

Este documento explica **qué pasa por dentro**, en el orden en que pasa.
Para saber en qué archivo está cada cosa, ver [`MAPA.md`](MAPA.md).

---

## 1. Los cuatro programas

| Programa | Archivo principal | Quién lo usa | Qué hace |
|---|---|---|---|
| `vigiad` | `src/vigiad.c` | systemd (servicio) | Mide, compara contra lo normal, explica y guarda cifrado |
| `vigia` | `src/cli/*.c` | el usuario | Descifra con contraseña, reporta, exporta, notifica |
| `vigia-replay` | `src/replay.c` | el experimento | Recalcula el modelo sobre un CSV ya grabado |
| `loadgen` | `tools/loadgen.c` | el experimento | Genera carga conocida de CPU o memoria |

`vigiad` y `vigia-replay` comparten **el mismo modelo** (`src/baseline.c`):
lo que `replay` calcula es exactamente lo que el daemon habría calculado
con otros parámetros.

---

## 2. Una muestra, de principio a fin

El daemon repite este ciclo cada `-i` milisegundos (5 000 en el servicio,
1 000 en la demo).

```
 1. esperar      clock_nanosleep hasta la hora exacta siguiente
 2. medir        collect_sample()  → 13 números (struct sample)
 3. programas    procs_scan()      → CPU y RAM de cada programa
 4. modelo       calibrando: baseline_calibrate
                 monitoreando: baseline_judge → struct verdict
 5. explicar     attribute()       → struct explanation (causa + programa)
 6. formatear    format_row()      → una línea de texto CSV
 7. guardar      storage_append()  → cifrada en history.vgl
                 status_save()     → archivo status (sin contraseña)
 8. avisar       mensaje en stderr si la alerta empezó o terminó
```

### Paso 1: esperar sin desfasarse

En vez de "dormir 1 segundo" (que se va atrasando un poco cada vez), el
daemon calcula **la hora exacta** de la siguiente muestra y duerme hasta
ella con `clock_nanosleep(..., TIMER_ABSTIME, ...)`. Si la muestra tardó
30 ms, el siguiente sueño dura 970 ms.

### Paso 2: medir (`collect.c`)

Cada métrica sale de un archivo de texto que el kernel publica.

| Métrica | Fuente | Cómo se calcula |
|---|---|---|
| `cpu_pct` | `/proc/stat` | `100 · (Δtotal − Δidle) / Δtotal` entre dos lecturas |
| `mem_pct` | `/proc/meminfo` | `100 · (MemTotal − MemAvailable) / MemTotal` |
| `swap_pct` | `/proc/meminfo` | `100 · (SwapTotal − SwapFree) / SwapTotal` |
| `temp_c` | `/sys/class/hwmon/hwmonN/temp1_input` | miligrados / 1000 |
| `psi_*_pct` | `/proc/pressure/{cpu,memory,io}` | `100 · Δ(µs esperando) / Δ(µs reales)` |
| `latency_us` | medición propia | pide dormir 10 ms y mide cuánto se pasó |
| `throttle_pct` | `/sys/.../cpufreq/` | cuánto está la frecuencia permitida bajo la máxima |
| `swapio_pps` | `/proc/vmstat` | páginas de swap entrada+salida por segundo |
| `disk_full_pct` | `statvfs("/")` | igual que `df` |
| `disk_io_ms` | `/proc/diskstats` | tiempo medio por petición en el intervalo |
| `gpu_pct` | `/sys/class/drm/cardN/device/gpu_busy_percent` | opcional |

Varias de estas fuentes son **contadores que solo crecen** (tiempo total
de CPU, microsegundos esperando). Por eso `collect.c` guarda la lectura
anterior y calcula la **diferencia** en cada muestra.

Si una fuente no existe o no se puede leer, `valid[m]` queda en `false` y
el resto del programa ignora esa métrica. El daemon nunca se cae por una
métrica faltante.

### Paso 3: programas (`procs.c`)

Recorre `/proc/<pid>/stat` de cada proceso y **suma por nombre**: un
navegador con 30 procesos cuenta como un programa. Para cada nombre guarda:

- su uso de CPU actual (% de un núcleo) y su RAM (MB);
- su **uso normal**: el promedio durante la calibración.

El "exceso" de un programa es `uso actual − uso normal`. Eso es lo que
usa la atribución para culpar a alguien.

---

## 3. El modelo (`baseline.c`)

### 3.1 Calibración en dos mitades

Durante las primeras `-c` muestras el daemon solo aprende.

**Primera mitad: lo normal de cada métrica.** Para cada métrica `x` se
calcula la media `μ` y la desviación estándar `σ` con el **algoritmo de
Welford**, que no necesita guardar las muestras:

```
n    = n + 1
δ    = x − μ
μ    = μ + δ / n
M2   = M2 + δ · (x − μ)          (con el μ ya actualizado)
σ    = √( M2 / (n − 1) )         al terminar
```

Al terminar se aplica un **piso**: `σ = max(σ, piso de la métrica)`. En
reposo `σ` puede ser casi 0 y cualquier cambio mínimo daría una `z`
enorme. Ejemplos de piso: 2 puntos para CPU, 2 °C para temperatura,
100 µs para latencia.

**Segunda mitad: lo normal del índice con pesos.** Con `μ` y `σ` ya fijos
se calcula el índice `I` de cada muestra (ver 3.2) y, otra vez con Welford,
su media `μ_I` y su desviación `σ_I` (con piso 0.5).

¿Por qué dos mitades? Porque `I` necesita `μ` y `σ` para existir. Así no
hay que guardar las muestras ni usar memoria dinámica.

### 3.2 Cada muestra durante el monitoreo

```
1. desviación normalizada   z_i = (x_i − μ_i) / σ_i
2. suavizado EWMA           s_i = α · z_i + (1 − α) · s_i(anterior)     α = 0.3
3a. índice max              D = max(0, s_1, s_2, ..., s_13)
3b. índice con pesos        I = Σ w_i · max(0, s_i)
4. causa                    max:   la métrica con mayor s_i
                            pesos: la métrica con mayor w_i · s_i
5. límite                   max:   2
                            pesos: μ_I + k · σ_I                       k = 5
6. alerta                   índice ≥ límite durante 5 muestras seguidas
                            (y se apaga igual: 5 seguidas por debajo)
```

Los dos índices se calculan **siempre** y se guardan en el CSV. La opción
`-m max|weights` solo decide cuál de los dos dispara la alerta.

**Por qué el suavizado:** una sola muestra rara (un pico de 1 s) apenas
mueve `s`. Con `α = 0.3`, cada muestra nueva pesa 30 % y la historia 70 %.

**Por qué `max(0, s_i)` en el índice con pesos:** una métrica "mejor que lo
normal" (por ejemplo, disco más vacío) no debe restar y esconder otra que
está peor.

**Por qué esos pesos:** la presión (PSI) y la latencia miden **espera**,
que es lo que el usuario siente como lentitud. El uso de CPU o RAM solo
dice que la máquina trabaja. Compilar al 100 % de CPU sin que nadie espere
es normal.

| Métricas | Peso |
|---|---|
| `psi_cpu_pct`, `psi_mem_pct` | 1.0 |
| `latency_us` | 0.8 |
| `psi_io_pct` | 0.7 |
| `swapio_pps`, `disk_io_ms` | 0.3 |
| `swap_pct`, `throttle_pct`, `disk_full_pct` | 0.1 |
| `cpu_pct`, `mem_pct`, `temp_c`, `gpu_pct` | 0.02 |

Solo importan las **proporciones** entre pesos: si se multiplican todos por
una constante `c`, también `I`, `μ_I` y `σ_I` se multiplican por `c`, y la
alerta no cambia.

**Histéresis:** la alerta solo cambia de estado si **5 muestras seguidas**
contradicen el estado actual. Así no parpadea cuando el índice oscila
alrededor del límite.

**Mejora:** si alguna métrica está 2σ **por debajo** de lo normal (`−s_i ≥
2`) durante 5 muestras y nada está degradado, el sistema está "mejor que su
baseline".

### 3.3 Ejemplo con números (método con pesos)

Supongamos `μ_I = 0.9`, `σ_I = 0.5`, `k = 5` → límite = `0.9 + 5·0.5 = 3.4`.

| Situación | s de PSI CPU | s de latencia | s de CPU | I | ¿alerta? |
|---|---|---|---|---|---|
| Reposo | 0.2 | 0.1 | 0.3 | 1.0·0.2 + 0.8·0.1 + 0.02·0.3 = **0.29** | no |
| Compilar (CPU alta, nadie espera) | 0.5 | 0.8 | 27 | 0.5 + 0.64 + 0.54 = **1.68** | no |
| Degradación (todo espera) | 6 | 5 | 30 | 6 + 4 + 0.6 = **10.6** | sí, tras 5 muestras |

Con el método max, "compilar" daría `D = 27 ≥ 2` → falsa alarma. Eso es
justo lo que pedía el profesor evitar. (Los números son ilustrativos; los
reales están en `docs/comparacion.md`.)

---

## 4. La explicación (`attribution.c`)

Reglas `if` explícitas, sin aprendizaje automático. Primero se mira **qué
métrica** es la causa, y luego **qué programa** está más por encima de su
uso normal.

| Métrica causa | Regla | Texto |
|---|---|---|
| CPU, presión CPU, latencia | programa con más exceso de CPU, si ≥ 10 % de un núcleo | "CPU ocupada por P" / "ningún programa destaca" |
| temperatura, con CPU también alta | lo mismo | "CPU calentada por la carga de P" |
| temperatura, con CPU normal | — | "problema de enfriamiento" |
| límite de frecuencia | — | "throttling" |
| RAM, swap, presión memoria, actividad swap | programa con más exceso de RAM, si ≥ 50 MB | "RAM ocupada por P" |
| disco lleno | — | "el disco se llena" |
| presión E/S, latencia disco | — | "almacenamiento lento" |
| GPU | — | "GPU más ocupada" |

**Memoria del episodio:** cuando la carga termina, el índice tarda unos
segundos en bajar (suavizado, calor que no se va). En esa cola ya ningún
programa destaca, así que se sigue culpando al que se encontró antes en el
mismo episodio.

Además se guarda una lista de los **5 programas** con más exceso en cada
muestra, para que el reporte los sume por episodio.

---

## 5. Guardar (`storage.c` y `record.h`)

### La fila CSV

Una muestra es una línea de texto con columnas fijas (`record.h`):

```
time, phase, <13 métricas crudas>, index, cause, alert, improved,
reason, process, amount, programs, index_max, cause_max, index_w,
cause_w, threshold, <μ y σ de cada métrica>, mu_index, sigma_index
```

Las **métricas crudas** se guardan siempre. Gracias a eso `vigia-replay`
puede recalcular todo después.

### El historial cifrado

```
history.vgl = "VIGIA1\n" + registro + registro + ...
registro    = [2 bytes: tamaño] [crypto_box_seal(letra + texto, clave pública)]
letra       = 'S' una muestra   |   'B' las columnas de la baseline
```

- `crypto_box_seal` (libsodium) cifra con la **clave pública**. El daemon
  puede escribir, pero **no puede leer** lo que escribió.
- Para ahorrar espacio, `μ` y `σ` no van en cada fila: se escriben una vez
  en un registro `B` cuando la baseline está lista o el daemon arranca.
- Cuando el archivo pasa de 64 MB se renombra a `history.vgl.1` y empieza
  uno nuevo.

### Los archivos en claro

| Archivo | Modo | Contenido | Para qué |
|---|---|---|---|
| `baseline.state` | 0600 | `μ`, `σ` de cada métrica y `μ_I`, `σ_I` | no recalibrar al reiniciar |
| `programs.state` | 0600 | uso normal de cada programa | lo mismo, por programa |
| `status` | 0644 | estado, índice, límite, totales | el notificador lo lee sin contraseña |

Se escriben de forma **atómica**: primero a `archivo.tmp`, luego
`rename()`. Si el equipo se apaga a mitad, queda el archivo viejo completo,
nunca uno a medias.

---

## 6. La herramienta del usuario (`src/cli/`)

### Las claves (`vigia init`)

```
1. crypto_box_keypair       → clave pública + clave secreta
2. contraseña + sal → Argon2id (crypto_pwhash) → clave K de 32 bytes
3. secret.key = "VIGIAKEY1\n" + sal + nonce + crypto_secretbox(secreta, K)
4. public.key = la pública en hexadecimal (se le da al daemon)
```

Argon2id es **lento a propósito**: probar contraseñas por fuerza bruta sale
caro.

### Leer el historial (`report`, `export`)

```
contraseña → Argon2id → K → abre secret.key → clave secreta
para cada registro: crypto_box_seal_open → texto → función del comando
```

`read_history()` recibe un **puntero a función** (`record_fn`): la misma
rutina de lectura sirve para `export` (escribe cada fila) y para `report`
(cuenta episodios).

### El reporte

Agrupa las muestras con alerta en **episodios** (alerta encendida sin
interrupción). De cada episodio guarda el pico del índice, la causa en ese
pico y los programas que contribuyeron. Al final añade la **capa de
eventos**: paquetes de pacman y servicios habilitados en las 24 h previas.

### Notificaciones (`status`, `notify`)

Leen solo el archivo `status`, sin contraseña. Para no molestar, una
notificación necesita: índice ≥ 2 × límite, en 2 revisiones seguidas, y 30
minutos desde la anterior. El resumen semanal compara los totales con los
de la semana pasada.

### Arranque (`boot`)

Ejecuta `systemd-analyze time` (sin shell, con `fork` + `execvp`), guarda
la duración en `~/.local/state/vigia/boots.csv` y la compara con los
arranques anteriores con la misma `z = (x − μ)/σ`.

---

## 7. Reprocesar (`replay.c`)

```
vigia-replay -m weights -t 3 -a 0.3 -w psi_cpu_pct=2 data/demo.csv
```

1. **Primera pasada:** cuenta cuántas filas son de calibración.
2. **Segunda pasada:** para cada fila toma las métricas crudas y las pasa a
   las mismas funciones del daemon: `baseline_calibrate` (que decide
   sola las dos mitades) y `baseline_judge` (monitoreo).
3. Escribe un CSV con los dos índices, el límite y la alerta.

`scripts/compare.py` llama a `vigia-replay` con muchas combinaciones
(método, k, pesos, α) y **solo cuenta**: si cada carga se detectó, cuánto
tardó y cuántas falsas alarmas hubo. El modelo nunca se reimplementa en
Python.

---

## 8. El experimento (`make demo`)

```
calibración 120 s │ reposo │ 1. CPU todos los núcleos (frontera)
                  │ reposo │ 2. RAM retenida 25 %       (no debe avisar)
                  │ reposo │ 3. uso intenso, mitad de núcleos (no debe avisar)
                  │ reposo │ 4. degradación: 2× hilos + memoria en un cgroup
                  │        │    con MemoryHigh=1G      (sí debe avisar)
```

La degradación usa `systemd-run --user --scope -p MemoryHigh=1G` para que
solo `loadgen` se quede sin memoria: el resto del sistema no se afecta y no
hace falta sudo.

Al final: `vigia export` → `data/demo.csv` → `plot.py` → `docs/demo-completa.png` y
`compare.py` → `docs/comparacion.md`.
