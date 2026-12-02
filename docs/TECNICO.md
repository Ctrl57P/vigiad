# Vigía — documentación técnica

> La presentación del proyecto está en el [README](../README.md). Aquí está
> el detalle técnico: el modelo completo, los resultados, la instalación y
> todas las opciones.

Daemon local para Linux que modela el rendimiento normal de un sistema
(su *baseline*), detecta cuándo se degrada y señala la causa probable.
No usa la red en ningún momento.

Proyecto de la materia **Modelado y Simulación**.

![Gráfica del experimento de demostración](demo-completa.png)

## Qué demuestra la gráfica

Es un experimento controlado: se calibra la baseline con el sistema en
reposo, se inyectan cuatro cargas conocidas y se observa qué detecta Vigía.
La pregunta no es solo si avisa, sino **si sabe cuándo no avisar**: un
equipo que trabaja mucho no está necesariamente degradado.

| Carga inyectada | ¿Debe avisar? | Método con pesos (el del daemon) | Método max (anterior) |
|---|---|---|---|
Corrida del 2026-12-02 en una laptop de 4 núcleos y 3.5 GB de RAM.

| Carga inyectada | ¿Debe avisar? | Método con pesos (el del daemon) | Método max (anterior) |
|---|---|---|---|
| CPU en los 4 núcleos | frontera (las tareas esperan ~1.4 % del tiempo) | sí, a los 37 s (I ≈ 2.2 la mayor parte, pico 8.6; umbral 2.70) | sí, a los 5 s |
| ~250 MB de RAM retenidos, sin usarlos | no | **no** (I ≈ 0.2) | sí ✗ (D ≈ 2.4) |
| Uso intenso normal: 2 de 4 núcleos al 100 % | no | **no** (I ≈ 0.8) | sí ✗ (D ≈ 25) |
| Degradación: 8 hilos de CPU + un programa que no cabe en su límite de memoria | sí | **sí, a los 5 s** (I ≈ 110) | sí, a los 5 s |

- El daemon corrió con `-m weights`. La columna "método max" sale de
  reprocesar la misma grabación con `vigia-replay -m max`.
- La carga frontera tardó 37 s en avisar: con 4 núcleos ocupados las
  tareas casi no esperaban (presión de CPU ≈ 1.4 %) y el índice se quedó
  justo abajo del umbral hasta que la espera subió.
- Una falsa alarma de 7 s, unos 24 s después de quitar la degradación:
  presión de E/S mientras el sistema regresaba a RAM las páginas que la
  carga había mandado a swap. Es un efecto real de la carga, pero ya fuera
  de ella.
- Causa probable en las dos alertas de las cargas: presión de CPU,
  programa `loadgen` (el generador de carga del experimento).
- La tabla completa con varios valores de `k`, pesos y `α` está en
  [docs/comparacion.md](comparacion.md) (ver "Comparar métodos").

Los momentos de cada carga están en `data/demo-events.csv`. El CSV con
las muestras (`data/demo.csv`) no se publica, porque incluye los nombres
de los programas abiertos en el equipo de la prueba. `make demo` lo
genera de nuevo en cualquier equipo.

## El modelo

Para cada métrica `x`, durante la calibración se calculan su media `μ` y
su desviación estándar `σ`. Después, en cada muestra:

| Paso | Fórmula | Para qué |
|---|---|---|
| Desviación normalizada | `z = (x − μ) / σ` | Qué tan lejos de lo normal está la métrica |
| Suavizado (EWMA) | `s_t = α·z_t + (1−α)·s_{t−1}`, `α = 0.3` | Ignorar picos aislados |
| Índice con pesos | `I = Σ wᵢ · max(0, sᵢ)` | Un solo número que combina las métricas según cuánto afectan al usuario |
| Umbral | `μ_I + k·σ_I`, `k = 5` | `μ_I` y `σ_I` se miden en la calibración: qué valores toma `I` cuando todo está normal |
| Causa probable | la métrica con mayor `wᵢ · sᵢ` | El término que más aporta al índice |
| Alerta | `I ≥ μ_I + k·σ_I` durante 5 muestras seguidas | Avisar solo si la desviación se sostiene |
| Mejora | alguna `sᵢ ≤ −2` durante 5 muestras seguidas, sin alerta | Detectar que el sistema está mejor que su baseline |

El método anterior sigue disponible (`-m max`, valor por defecto del
daemon): índice `D = max(0, sᵢ)`, causa la métrica con mayor `sᵢ`, alerta
con `D ≥ 2`. El CSV guarda siempre los dos índices.

### Los pesos

Están en una tabla al inicio de `src/baseline.c` (`default_weight`) y se
cambian sin recompilar con `-w nombre=peso,...`.

| Métricas | Peso | Por qué |
|---|---|---|
| Presión de CPU y de memoria (PSI) | 1.0 | Miden el tiempo que las tareas **esperaron** un recurso: es lo que el usuario nota como lentitud |
| Latencia de respuesta | 0.8 | Efecto directo: el sistema tarda en atender |
| Presión de E/S | 0.7 | Igual que las otras PSI, pero el disco tiene ráfagas normales (guardar un archivo) |
| Actividad de swap, latencia de disco | 0.3 | Síntomas de escasez que también aparecen en trabajo normal |
| Swap en uso, límite de frecuencia, disco lleno | 0.1 | Estados, no esperas; dan contexto |
| Uso de CPU, uso de RAM, temperatura, GPU | 0.02 | Solo dicen que el equipo trabaja. Medidas contra una baseline en reposo, sus `z` son enormes con uso normal (media CPU ocupada da `z ≈ 25`), así que su peso debe ser pequeño para que solas nunca disparen la alerta |

Los pesos de uso empezaron en 0.1 y se bajaron a 0.02 con datos reales: con
0.1, la carga de 8 núcleos daba `I ≈ 3.8` y una falsa alarma.

### Detalles del modelo

- **Calibración en dos mitades.** `I` necesita `μ` y `σ` de cada métrica,
  que no existen hasta terminar de calibrar. Por eso la primera mitad de
  las muestras de calibración aprende `μ` y `σ`, y la segunda mitad
  calcula `I` con ellos y aprende `μ_I` y `σ_I`. Así `σ_I` se mide con
  datos que no se usaron para calcular `μ` y `σ`, y no sale artificialmente
  pequeña.
- **Solo cuenta lo peor que lo normal.** Cada término usa `max(0, sᵢ)`: si
  una métrica está mejor que de costumbre (por ejemplo, menos RAM usada
  porque cerraste el navegador), no debe restar y esconder otra que está
  peor.
- **Piso de σ.** Un sistema en reposo es tan estable que `σ` puede ser casi
  cero y cualquier cambio mínimo daría una `z` enorme. Cada métrica tiene un
  `σ` mínimo (por ejemplo, 2 puntos porcentuales para CPU y 2 °C para
  temperatura), y `σ_I` tiene un mínimo de 0.5.
- **El umbral depende de la calibración.** En la corrida de la gráfica
  (2026-12-02, 4 núcleos) `μ_I = 0.20` y se aplicó el piso de `σ_I = 0.5`:
  el umbral quedó en 2.70. En corridas anteriores en un equipo de 16
  núcleos fue 4.57 (`σ_I = 0.85`), 6.35 (con un pico de presión de E/S
  durante la calibración) y 2.56. En todas, el método con pesos detectó la
  degradación y no avisó con la RAM retenida ni con el uso intenso.
- **Histéresis.** La alerta se apaga con la misma regla con la que se
  enciende (5 muestras seguidas bajo el umbral), para que no parpadee.
- **Baseline persistente.** `μ`, `σ`, `μ_I` y `σ_I` se guardan en disco; al
  reiniciar el daemon no vuelve a calibrar (salvo con `-r`). Una baseline
  guardada por una versión anterior (sin `μ_I`) provoca una calibración
  nueva.

## Comparar métodos con la misma grabación

`vigia-replay` vuelve a pasar un CSV grabado por las **mismas funciones del
daemon** (`src/baseline.c`; no es una copia en Python) con otros pesos,
otro `k` u otro `α`. Usa los valores crudos de cada métrica, que el CSV
guarda en todas las filas, incluidas las de calibración. Los ejemplos
usan `data/demo.csv`, que crea `make demo`.

```sh
./build/vigia-replay -m weights -t 3 data/demo.csv salida.csv
./build/vigia-replay -m max -a 0.1 data/demo.csv
./build/vigia-replay -m weights -w psi_cpu_pct=2,cpu_pct=0 data/demo.csv
.venv/bin/python scripts/compare.py data/demo.csv data/demo-events.csv docs/comparacion.md
```

Comprobación: al reprocesar `data/demo.csv` con la configuración del
daemon, las alertas coinciden en las 420 muestras de monitoreo (0
diferencias).

`scripts/compare.py` solo cuenta resultados: corre `vigia-replay` con cada
configuración y, para cada carga, dice si hubo alerta y cuánto tardó, más
las falsas alarmas. Resultado de la corrida de la gráfica (extracto de
[docs/comparacion.md](comparacion.md)):

| Método | k | Pesos | CPU 4 núcleos (frontera) | RAM retenida (no) | Uso intenso (no) | Degradación (sí) | Falsas alarmas | Segundos en alerta indebida |
|---|---|---|---|---|---|---|---|---|
| max | — | — | sí (5 s) | sí ✗ | sí ✗ | sí (5 s) | 2 | 133 |
| pesos | 3 | propuesta | sí (7 s) | no ✓ | no ✓ | sí (5 s) | 1 | 8 |
| pesos | 5 | propuesta | sí (37 s) | no ✓ | no ✓ | sí (5 s) | 1 | 7 |
| pesos | 10 | propuesta | sí (37 s) | no ✓ | no ✓ | sí (5 s) | 0 | 0 |
| pesos | 5 | profesor (CPU 0.7, RAM 0.4) | sí (5 s) | no ✓ | sí ✗ | sí (5 s) | 1 | 49 |
| pesos | 5 | iguales (todas 1) | sí (5 s) | sí ✗ | sí ✗ | sí (5 s) | 2 | 143 |

Lo que se lee en la tabla:

- Combinar con pesos no basta: con los pesos del ejemplo (CPU 0.7, RAM
  0.4) o con todos iguales, `I` sigue dominada por el uso de CPU y avisa
  con el uso intenso, como el máximo. Lo que separa los casos es **dar el
  peso a las métricas de espera (PSI, latencia)**.
- `k` decide qué tan pronto avisa la carga frontera (7 s con `k = 3`, 37 s
  con `k = 5`) y si se cuela la alerta de E/S después de la degradación
  (con `k = 10` ya no). La degradación se detecta en 5 s con cualquier `k`,
  porque su índice (≈ 110) está muy por encima de cualquier umbral
  razonable.
- Con `α = 0.1` el índice baja más lento: no hubo falsas alarmas, pero 23 s
  de alerta de más después de la degradación. Con `α = 0.6` responde más
  rápido (5 s de alerta indebida).

## La causa probable

Reglas explícitas, sin aprendizaje automático (`src/attribution.c`):

| Métrica peor | Conclusión |
|---|---|
| Uso de CPU, presión de CPU o latencia | El programa que más supera su uso normal de CPU |
| Temperatura, con CPU también alta | Calor causado por ese programa |
| Temperatura, con CPU normal | Problema de enfriamiento |
| Límite de frecuencia | *Throttling* térmico o de energía |
| RAM, swap, presión de memoria o actividad de swap | El programa que más supera su uso normal de RAM |
| Espacio en disco | El disco se está llenando |
| Presión de E/S o latencia de disco | Almacenamiento lento o saturado |

El "uso normal" de cada programa es su promedio durante la calibración; los
procesos se agrupan por nombre, así que una aplicación con muchos procesos
cuenta como una sola.

Además del programa principal, cada muestra guarda los cinco programas que
más superan su uso normal. El reporte los suma por episodio y los lista en
orden de contribución, con su promedio y su máximo.

El reporte añade una capa de eventos: para cada episodio lista los paquetes
instalados o actualizados (log de pacman) y los servicios habilitados en
las 24 horas anteriores.

## Métricas

| Métrica | Fuente |
|---|---|
| Uso de CPU | `/proc/stat` |
| Uso de RAM y swap | `/proc/meminfo` |
| Actividad de swap (páginas por segundo) | `/proc/vmstat` |
| Temperatura de CPU | `/sys/class/hwmon` |
| Límite de frecuencia de CPU (*throttling*) | `/sys/devices/system/cpu/*/cpufreq` |
| Presión de CPU, memoria y E/S (PSI) | `/proc/pressure/*` |
| Latencia de respuesta (retraso al despertar de un sleep de 10 ms) | medición propia |
| Espacio usado en el sistema de archivos raíz | `statvfs` |
| Latencia de disco (tiempo medio por petición) | `/proc/diskstats` |
| CPU y RAM por programa | `/proc/[pid]/stat` |
| Uso de GPU (opcional) | `/sys/class/drm/*/device/gpu_busy_percent` |
| Tiempo de arranque (`vigia boot`) | `systemd-analyze` |

Si una fuente no existe en el equipo, esa métrica se omite y el daemon
sigue funcionando con las demás.

## Privacidad y seguridad

- **Sin red.** El código no abre sockets, y el servicio de systemd corre con
  `PrivateNetwork=yes`: el kernel no le da interfaces de red.
- **Historial cifrado.** El daemon cifra cada muestra con una clave pública
  (`crypto_box_seal` de libsodium): puede escribir el historial pero no
  leerlo. La clave secreta se guarda cifrada con una contraseña propia del
  usuario (Argon2id + `crypto_secretbox`), distinta a la de sudo.
- **En claro solo hay agregados:** la baseline (`μ`, `σ`), el uso normal de
  cada programa (ambos legibles solo por el daemon) y un archivo de estado
  con el índice actual y totales. Los nombres de programas y las
  muestras van cifrados.
- **Servicio aislado:** usuario propio sin privilegios, sistema de archivos
  de solo lectura, sin acceso a `/home`, sin capacidades y con filtro de
  llamadas al sistema (`systemd/vigiad.service`).

Límites: no protege contra un atacante con root o con el kernel
comprometido. Un daemon comprometido no puede leer el pasado ni salir a la
red, pero sí falsear datos nuevos. Señalar un programa es una pista, no un
antivirus.

## Uso

Requisitos: `gcc`, `make`, `libsodium` y, para la gráfica, Python con
`matplotlib`.

```sh
make                # compila build/vigiad, build/vigia, build/vigia-replay y build/loadgen
make demo           # corre el experimento (~9 min): docs/demo.png, docs/demo-completa.png y docs/comparacion.md
make graph          # con el servicio instalado: gráfica de su historial real
```

Durante `make demo` hay que dejar el equipo en reposo. La carga de
degradación crea presión de memoria dentro de su propio cgroup con
`systemd-run --user` (`MemoryHigh=1G`), así que solo ese programa se queda
sin memoria; el resto del sistema no. Si `matplotlib` no
está instalado en el sistema:

```sh
python3 -m venv .venv && .venv/bin/pip install matplotlib
```

### Instalarlo como servicio

```sh
./build/vigia init              # crea las claves y pide la contraseña nueva
sudo ./scripts/install.sh       # instala y arranca vigiad
systemctl --user daemon-reload
systemctl --user enable --now vigia-notify.timer vigia-summary.timer
systemctl --user enable vigia-boot.service
```

El servicio calibra durante la primera hora (720 muestras cada 5 s) y
después compara.

### La herramienta `vigia`

| Comando | Qué hace | Pide contraseña |
|---|---|---|
| `vigia init` | Crea el par de claves | la define |
| `vigia report` | Reporte: baseline, resumen, episodios con su causa, eventos | sí |
| `vigia export [archivo.csv]` | Descifra el historial a CSV | sí |
| `vigia top [-l segundos]` | Tabla en vivo al estilo `nvidia-smi`: cada métrica ahora, hoy, ayer, la semana pasada y su normal (coloreada por `z`), procesos, y programas y paquetes nuevos de los últimos 7 días. Con `-l` se redibuja | sí (una vez, al abrir) |
| `vigia status` | Estado actual e índice | no |
| `vigia notify` | Notificación si el estado cambió (lo llama un timer cada minuto) | no |
| `vigia notify --summary` | Notificación con el resumen del periodo (timer semanal) | no |
| `vigia boot` | Registra el tiempo de arranque y lo compara con los anteriores | no |

`vigia notify` no avisa de cualquier alerta estadística. Solo envía una
notificación si el índice llega al doble del umbral de alerta del método
en uso, se mantiene en dos revisiones seguidas y han pasado 30 minutos
desde la anterior. Las alertas leves y las mejoras quedan en el reporte, sin
notificación. Las tres constantes están al inicio de `src/cli/notify.c`.

Opciones generales: `-C` carpeta de claves (por defecto `~/.config/vigia`)
y `-D` carpeta de estado del daemon (por defecto `/var/lib/vigiad`). Los
intervalos de notificación se cambian en los timers de `systemd/`.

### El daemon a mano

```sh
./build/vigiad -i 1000 -c 60 -o datos.csv                    # CSV en claro
./build/vigiad -d estado/ -k ~/.config/vigia/public.key      # historial cifrado
```

| Opción | Significado | Valor por defecto |
|---|---|---|
| `-i` | Intervalo de muestreo en milisegundos | 5000 |
| `-c` | Muestras usadas para calibrar la baseline | 720 (una hora) |
| `-n` | Detenerse tras este número de muestras | 0 (sin límite) |
| `-o` | Archivo CSV en claro | — |
| `-d` | Carpeta de estado: historial cifrado, baseline y estado | — |
| `-k` | Clave pública para cifrar | `/etc/vigiad/public.key` |
| `-r` | Ignorar la baseline guardada y calibrar de nuevo | — |
| `-m` | Método de alerta: `max` o `weights` | `max` |
| `-t` | `k` del método con pesos: alerta con `I ≥ μ_I + k·σ_I` | 5 |
| `-a` | Factor `α` del suavizado EWMA | 0.3 |
| `-w` | Cambiar pesos, por ejemplo `-w psi_cpu_pct=1,cpu_pct=0.1` | tabla de `src/baseline.c` |

`-c` incluye las dos mitades de la calibración: la primera aprende cada
métrica y la segunda el índice con pesos.

Sin `-o` ni `-d`, el CSV sale por la salida estándar.

## Estructura

Hay un mapa con diagramas en [docs/MAPA.md](MAPA.md) y un mapa
detallado, función por función, en
[docs/reconstruccion/MAPA.md](reconstruccion/MAPA.md).

| Ruta | Contenido |
|---|---|
| `src/util.c` | Ayudas compartidas: leer números, partir CSV, rutas |
| `src/collect.c` | Colectores de métricas |
| `src/procs.c` | Uso de CPU y RAM por programa |
| `src/baseline.c` | El modelo: baseline, z, EWMA, los dos índices, pesos, alerta, mejora |
| `src/replay.c` | `vigia-replay`: el modelo sobre un CSV ya grabado |
| `src/attribution.c` | Reglas de causa probable |
| `src/storage.c` | Historial cifrado, baseline y estado en disco |
| `src/record.c` | Formato compartido entre daemon y herramienta |
| `src/vigiad.c` | Ciclo principal del daemon |
| `src/cli/` | Herramienta del usuario, un archivo por tema (ver `src/cli/cli.h`) |
| `tools/loadgen.c` | Generador de carga para el experimento |
| `scripts/demo.sh` | Experimento controlado |
| `scripts/plot.py` | Gráfica a partir del CSV |
| `scripts/compare.py` | Tabla comparativa de métodos (usa `vigia-replay`) |
| `scripts/install.sh` | Instalación del servicio |
| `systemd/` | Servicio del daemon y timers de notificación |

## Diseño

- **C11**; la única dependencia es libsodium. El daemon usa un solo hilo,
  tablas de tamaño fijo y unos 3 MB de RAM.
- Compilado con `-march=native` y opciones de endurecimiento (PIE, RELRO,
  protector de pila, `_FORTIFY_SOURCE=3`), con `-Wall -Wextra -Werror`.
- El daemon solo lee archivos de `/proc` y `/sys` y no ejecuta otros
  programas. La herramienta `vigia` ejecuta `notify-send` y
  `systemd-analyze` con argumentos fijos, sin shell.

## Límites conocidos

- El experimento dura minutos. Falta validar el modelo con datos de varios
  días de uso real, donde la baseline debe distinguir el uso normal de una
  degradación.
- Los pesos se eligieron con dos corridas del experimento en un solo
  equipo. Son una propuesta razonada, no un óptimo: con datos de varios
  días podrían ajustarse con `vigia-replay` sin repetir nada.
- En este equipo el swap es zram y `swapio_pps` se quedó en 0 durante la
  degradación (el kernel no contó esas páginas en `pswpin/pswpout`). La
  presión de memoria sí lo reflejó.
- La baseline es fija: se calcula una vez. No se adapta sola a cambios
  permanentes de uso (hay que recalibrar con `-r`).
- GPU: solo controladores que publican `gpu_busy_percent` (por ejemplo
  amdgpu). Con el controlador propietario de NVIDIA la métrica se omite.
- La latencia de E/S se atribuye al almacenamiento en general, no a un
  programa.

## Licencia

MIT. Ver [LICENSE](../LICENSE).
