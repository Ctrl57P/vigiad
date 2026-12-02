# Mapa del código de Vigía

> El detalle función por función, con números de línea, está en
> [`reconstruccion/MAPA.md`](reconstruccion/MAPA.md).

Cómo está armado el proyecto y qué camino sigue un dato desde que se mide
hasta que aparece en una notificación, un reporte o una gráfica.

## 1. Las tres piezas

```
 ┌────────────────────────────── SISTEMA (usuario "vigiad", sin red) ─────────────────────────────┐
 │                                                                                                │
 │   /proc  /sys                 vigiad  (el daemon)                    /var/lib/vigiad/          │
 │  ┌──────────┐     ┌─────────────────────────────────────────┐      ┌───────────────────────┐   │
 │  │ archivos │ lee │ medir → modelar → explicar → guardar    │ escribe│ history.vgl  CIFRADO │   │
 │  │ del      │────▶│                                         │─────▶│ *.state  lo "normal"  │   │
 │  │ kernel   │     │ solo tiene la clave PÚBLICA:            │      │ status      agregados │   │
 │  └──────────┘     │ puede cifrar, no puede descifrar        │      └───────────┬───────────┘   │
 │                   └─────────────────────────────────────────┘                  │               │
 └────────────────────────────────────────────────────────────────────────────────┼───────────────┘
                                                                                  │ lee
 ┌────────────────────────────── TU SESIÓN (tu usuario) ──────────────────────────┼───────────────┐
 │                                                                                ▼               │
 │   ~/.config/vigia/               vigia  (la herramienta)                                       │
 │  ┌───────────────────┐     ┌──────────────────────────────────────────────┐                    │
 │  │ public.key        │     │ report / export   piden la contraseña,       │──▶ reporte, CSV    │
 │  │ secret.key        │────▶│                   descifran history.vgl      │                    │
 │  │  (cifrada con tu  │     │ status / notify   leen solo "status",        │──▶ notificación    │
 │  │   contraseña)     │     │                   sin contraseña             │    de escritorio   │
 │  └───────────────────┘     │ boot              mide el tiempo de arranque │                    │
 │                            └──────────────────────────────────────────────┘                    │
 │   timers de systemd de usuario: cada minuto "vigia notify", cada semana "vigia notify --summary"│
 └────────────────────────────────────────────────────────────────────────────────────────────────┘
```

Por qué está partido así:

- El daemon corre aislado y **no conoce la contraseña**. Si alguien lo
  compromete, no puede leer el historial pasado ni salir a la red.
- El daemon **no puede mostrar notificaciones** (no tiene acceso a tu
  escritorio). Por eso deja un archivo `status` con datos generales y un
  timer de tu sesión lo revisa.

## 2. Un ciclo del daemon (lo que pasa en cada muestra)

`src/vigiad.c`, función `main`. Se repite cada `-i` milisegundos.

```
            ┌────────────────────────────────────────────────────────────┐
            │ esperar hasta la siguiente hora exacta (clock_nanosleep)   │
            └──────────────────────────────┬─────────────────────────────┘
                                           ▼
   collect.c   collect_sample()   13 números: CPU, RAM, swap, temperatura, presión ×3,
                                  latencia, límite de frecuencia, actividad de swap,
                                  disco lleno, latencia de disco, GPU
                                           ▼
   procs.c     procs_scan()       CPU y RAM de cada programa (suma por nombre)
                                           ▼
                         ┌── ¿ya hay baseline? ──┐
                      NO │                       │ SÍ
                         ▼                       ▼
   baseline.c   baseline_calibrate()    baseline_judge()
                actualiza μ y σ         z = (x − μ) / σ
                (Welford)               s = 0.3·z + 0.7·s      (EWMA)
                         │              D = la mayor s         (índice)
                         │              alerta si D ≥ 2 por 5 muestras
                         │              mejora si alguna s ≤ −2 por 5 muestras
                         │                       ▼
                         │   attribution.c  attribute()
                         │              reglas: métrica peor → causa → programa
                         ▼                       ▼
   vigiad.c     format_row()   una línea CSV con todo lo anterior
                                           ▼
   storage.c    storage_append()  cifra la línea (crypto_box_seal) → history.vgl
                status_save()     estado y totales → status
                                           ▼
            al terminar la calibración: baseline_calibrate() fija μ y σ,
            baseline_save() y programs_save() guardan lo normal del sistema
            y de cada programa, para no recalibrar al reiniciar
```

## 3. El modelo en una imagen

```
   valor medido x ──▶ z = (x − μ)/σ ──▶ EWMA (suaviza) ──▶ s  ┐
                       ▲                                       │  una s por métrica
                μ y σ de la calibración (1.ª mitad)            │
                (σ nunca menor que su piso)                    ▼
                                ┌──────────────────────────────┴──────────────┐
                    método max  │                               método pesos  │
                  D = max(0, s) │                   I = Σ wᵢ·max(0, sᵢ)       │
              causa: mayor s    │               causa: mayor wᵢ·sᵢ            │
              umbral: 2         │   umbral: μ_I + k·σ_I (μ_I, σ_I de la 2.ª   │
                                │           mitad de la calibración)          │
                                └──────────────┬──────────────────────────────┘
                                 el CSV guarda D e I; -m elige cuál alerta
                                 índice ≥ umbral 5 muestras seguidas → ALERTA
                                 max(−s) ≥ 2 sostenido y sin alerta  → MEJORA
```

`vigia-replay` (`src/replay.c`) llama a estas mismas funciones con las
filas de un CSV grabado, para probar otros pesos, `k` o `α`.

## 4. De la métrica a la causa (`src/attribution.c`)

```
   métrica peor                         regla                                   resultado
   ───────────────────────────────────  ──────────────────────────────────────  ─────────────────────────
   uso de CPU, presión de CPU,          programa más por encima de su uso        "CPU ocupada por P"
   latencia                             normal de CPU (≥ 10 % de un núcleo)      o "ninguno destaca"
   temperatura  y  CPU también alta     mismo programa                           "calor por la carga de P"
   temperatura  y  CPU normal           —                                        "problema de enfriamiento"
   límite de frecuencia                 —                                        "throttling"
   RAM, swap, presión de memoria,       programa más por encima de su uso        "RAM ocupada por P"
   actividad de swap                    normal de RAM (≥ 50 MB)                  o "ninguno destaca"
   disco lleno                          —                                        "el disco se llena"
   presión de E/S, latencia de disco    —                                        "almacenamiento lento"
   GPU                                  —                                        "GPU más ocupada"
```

"Uso normal" de un programa = su promedio durante la calibración
(`procs.c`). Un programa que no existía entonces tiene normal 0.

Durante un mismo episodio, si ya se culpó a un programa y luego ninguno
destaca (por ejemplo, el programa terminó pero el equipo sigue caliente),
se mantiene el programa ya señalado.

## 5. El cifrado (`src/storage.c` y `src/cli/keys.c`, `src/cli/history.c`)

```
 vigia init                                         vigiad (cada muestra)
 ──────────                                         ─────────────────────
 genera par de claves ─┬─▶ public.key ────────────▶ crypto_box_seal(fila, pública)
                       │                                      │
 contraseña ─ Argon2id ─▶ clave K                             ▼
                       │                            history.vgl = registro tras registro
 secret.key = crypto_secretbox(secreta, K)          [2 bytes de tamaño][fila cifrada]

 vigia report / export
 ─────────────────────
 contraseña ─ Argon2id ─▶ K ─▶ abre secret.key ─▶ clave secreta
 crypto_box_seal_open(registro, pública, secreta) ─▶ fila CSV original
```

Cada muestra lleva también la lista de los cinco programas que más superan
su uso normal (`procs_ranking`); `vigia report` los suma por episodio y los
muestra ordenados.

Tipos de registro (primera letra del texto descifrado): `S` una muestra,
`B` las columnas de la baseline (μ y σ), que se escriben una vez y no en
cada fila.

Toda la criptografía es de libsodium; el proyecto no implementa ningún
algoritmo de cifrado.

## 6. Archivos

| Archivo | Qué contiene | Funciones principales |
|---|---|---|
| `src/collect.h/.c` | Lista de métricas y cómo se lee cada una | `collect_init`, `collect_sample` |
| `src/procs.h/.c` | Uso de CPU y RAM por programa y su normal | `procs_scan`, `procs_ranking` |
| `src/baseline.h/.c` | El modelo estadístico: los dos índices, pesos, umbrales | `baseline_calibrate`, `baseline_judge`, `baseline_threshold`, `model_option` |
| `src/replay.c` | `vigia-replay`: el modelo sobre un CSV grabado | `main` |
| `src/attribution.h/.c` | Reglas de causa y su texto | `attribute`, `explanation_text` |
| `src/storage.h/.c` | Historial cifrado, baseline y estado en disco | `storage_append`, `baseline_save/load`, `status_save` |
| `src/record.h/.c` | Formato compartido: columnas del CSV, nombres de archivos | `record_header` |
| `src/vigiad.c` | Ciclo principal del daemon | `main`, `format_row` |
| `src/cli/*.c` | Herramienta del usuario, un archivo por comando o tema | `cmd_init` (keys.c), `cmd_report` (report.c), `cmd_export` (history.c), `cmd_status`/`cmd_notify` (notify.c), `cmd_boot` (boot.c) |
| `src/util.h/.c` | Ayudas compartidas por todos los programas | `parse_number`, `csv_split`, `at_least` |
| `tools/loadgen.c` | Carga artificial para el experimento (cpu, mem, thrash) | `run_cpu`, `run_mem` |
| `scripts/demo.sh` | El experimento completo | — |
| `scripts/plot.py` | Dibuja la gráfica desde el CSV | — |
| `scripts/compare.py` | Tabla comparativa de métodos con `vigia-replay` | — |
| `scripts/install.sh` | Instala el servicio (requiere sudo) | — |
| `systemd/` | Servicio aislado del daemon y timers de notificación | — |

Quién usa a quién:

```
 vigiad.c ──▶ collect.c   procs.c   baseline.c   attribution.c ──▶ procs.c
          ──▶ storage.c ──▶ libsodium
          ──▶ record.c

 vigia-replay (replay.c) ──▶ baseline.c   collect.c (solo los nombres)

 cli/*.c  ──▶ record.c   attribution.c (solo el texto)   collect.c (solo los nombres)
          ──▶ libsodium
          ──▶ notify-send, systemd-analyze   (programas externos, con argumentos fijos)
```

## 7. El experimento (`make demo`)

```
 vigia init (clave desechable) ─▶ vigiad -m weights -d ... (historial cifrado)
   │ 120 s calibración │ 45 s reposo │
   │ CPU 1 hilo por núcleo (frontera) │ reposo │ RAM retenida, 25 % máx. (no) │ reposo │
   │ CPU en la mitad de los núcleos (no) │ reposo │ CPU 2 hilos por núcleo + thrash en cgroup de 1 GB (sí) │ reposo │
 vigia export ─▶ data/demo.csv ─┬▶ plot.py ─▶ docs/demo-completa.png
                                ├▶ plot_simple.py ─▶ docs/demo.png
                                └▶ compare.py ─▶ vigia-replay ×N ─▶ docs/comparacion.md
 vigia report ─▶ build/demo-report.txt
```
