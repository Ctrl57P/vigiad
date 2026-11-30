# Mapa detallado del código de Vigía

Qué hay en cada archivo, qué hace cada función, qué datos guarda y quién
lo usa. Corresponde al código **después de la reescritura** del
2026-11-28. Los números de línea sirven para ubicarse.

Para el *cómo funciona* ver [`FUNCIONAMIENTO.md`](FUNCIONAMIENTO.md).

**Consejo de lectura:** empieza por `src/vigiad.c`, función `main` (al
final del archivo). Cuenta toda la historia del daemon en 10 líneas, y
cada paso es una función de arriba.

---

## 1. Vista general

```
                         ┌───────────────┐
                         │  collect.c/.h │  13 métricas del kernel
                         └──────┬────────┘
                                │ struct sample
 ┌───────────┐          ┌───────▼────────┐          ┌────────────────┐
 │ procs.c/.h│◀─────────│   vigiad.c     │─────────▶│ storage.c/.h   │──▶ libsodium
 │ programas │          │ ciclo principal│          │ historial,     │
 └─────▲─────┘          └───┬────────┬───┘          │ estado         │
       │                    │        │              └────────────────┘
       │        struct      │        │ struct
       │        verdict     ▼        ▼ explanation
       │          ┌──────────────┐ ┌──────────────────┐
       └──────────│attribution.c │ │  baseline.c/.h   │  EL MODELO
                  │ reglas       │ │  μ σ z EWMA D I  │
                  └──────────────┘ └────────▲─────────┘
                                            │ mismo código
                                   ┌────────┴────────┐
                                   │   replay.c      │  reprocesa CSV
                                   └─────────────────┘

 util.c/.h     ayudas que usan todos (números, CSV, rutas)
 record.c/.h   formatos compartidos daemon ↔ CLI (CSV, status, clave)
 src/cli/      la herramienta "vigia", un archivo por tema
```

### Qué se compila con qué (`Makefile`)

| Programa | Archivos | Bibliotecas |
|---|---|---|
| `build/vigiad` | `vigiad.c baseline.c storage.c` + COMMON | `-lm -lsodium` |
| `build/vigia` | `src/cli/*.c` + COMMON | `-lm -lsodium` |
| `build/vigia-replay` | `replay.c baseline.c collect.c util.c` | `-lm` |
| `build/loadgen` | `tools/loadgen.c util.c` | `-pthread` |

COMMON = `util.c collect.c procs.c attribution.c record.c`.

`CFLAGS += -Isrc` permite que `src/cli/*.c` y `tools/*.c` incluyan los
`.h` de `src/` con `#include "record.h"`. `compile_flags.txt` le dice lo
mismo al editor (clangd).

---

## 2. Las estructuras de datos

Seguir estas estructuras es la forma más rápida de entender el programa.

```
struct sample        (collect.h)     una medición
  value[13]  valid[13]
        │
        ▼
struct baseline      (baseline.h)    lo normal + el estado del modelo
  cfg (struct model: method, alpha, k, weight[13])
  count/mean/m2/sigma[13]            calibración 1.ª mitad
  index_count/mean/m2/sigma          calibración 2.ª mitad
  ewma[13]  streak  alert  ...       monitoreo
        │
        ▼
struct verdict       (baseline.h)    el juicio de una muestra
  z[13]  index_max cause_max  index_w cause_w
  index cause threshold alert  gain best improved
        │
        ▼
struct explanation   (attribution.h) el porqué
  reason  process  amount  top[5]  n_top  top_is_memory
        │
        ▼
fila CSV (texto) ──▶ cifrada en history.vgl      struct status ──▶ archivo status
```

| Estructura | Dónde | Para qué |
|---|---|---|
| `struct sample` | `collect.h:26` | los 13 valores de una muestra y cuáles son válidos |
| `struct model` | `baseline.h:21` | ajustes: método, α, k, pesos |
| `struct baseline` | `baseline.h:36` | μ, σ, μ_I, σ_I y el estado del monitoreo |
| `struct verdict` | `baseline.h:63` | resultado de juzgar una muestra |
| `struct culprit` | `procs.h:11` | un programa y su exceso sobre lo normal |
| `struct explanation` | `attribution.h:26` | causa, programa culpable, contribuyentes |
| `struct status` | `record.h:66` | contenido del archivo `status` (estado + totales) |
| `struct options` | `vigiad.c:34` | lo que se pidió en la línea de comandos |
| `struct daemon` | `vigiad.c:46` | todo lo que el daemon recuerda entre muestras |
| `struct counter` | `collect.c:68` | un contador del kernel y su lectura anterior |
| `struct program` | `procs.c:20` | una fila de la tabla de programas |
| `struct secret_file` | `cli/keys.c:27` | las partes de `secret.key` |
| `struct report`, `struct episode` | `cli/report.c:34-46` | lo que junta el reporte |
| `struct memory` | `cli/notify.c:102` | lo que `notify` recuerda entre llamadas |

---

## 3. El núcleo (`src/`)

### `util.h` / `util.c` — ayudas compartidas (40 + 86 líneas)

Cada función estaba copiada en 2 a 4 archivos antes de reunirlas aquí.

| Función | Línea | En Python sería | Qué hace |
|---|---|---|---|
| `text_to_number` | 10 | `float(t)` + rango, sin salir | texto → número; `false` si no es válido |
| `parse_number` | 26 | ídem, con `sys.exit` | para opciones: si es inválido, termina con mensaje |
| `parse_whole` | 37 | `int(float(t))` | ídem, exige número entero |
| `csv_split` | 51 | `line.split(",")` | parte una línea por comas **sin copiar** |
| `at_least` | 66 | `max(v, piso)` | valor con piso (σ nunca casi 0) |
| `join_path` | 71 | `os.path.join` | `dir/archivo` |
| `append` | 76 | `buf += f"..."` | agrega texto con formato sin pasarse del tamaño |

### `collect.h` / `collect.c` — medir (48 + 417 líneas)

Organizado en cuatro secciones: nombres, ayudas, valores actuales y
contadores.

| Función | Línea | Qué hace |
|---|---|---|
| `metric_name` / `_label` / `_unit` | 46-48 | `M_CPU` → `"cpu_pct"` / `"CPU usage"` / `"%"` |
| `metric_name_or_empty` | 50 | igual, pero `""` para -1 (sin métrica) |
| `metric_from_name` | 55 | `"cpu_pct"` → `M_CPU`, o -1 |
| `counter_step` | 75 | guarda la lectura nueva de un contador y dice cuánto creció |
| `set` | 87 | marca una métrica como medida con su valor |
| `read_number` | 94 | el primer número de un archivo de `sysfs` |
| `read_key` | 107 | el número de la línea `"clave valor"` (meminfo, vmstat) |
| `read_memory` | 128 | % de RAM y de swap |
| `find_temp_sensor` / `read_temperature` | 148 / 174 | sensor de CPU en `hwmon` |
| `read_latency` | 189 | duerme 10 ms y mide el retraso |
| `read_throttle` | 207 | cuánto está limitada la frecuencia |
| `read_disk_full` | 233 | % usado de `/` |
| `find_gpu` / `read_gpu` | 248 / 262 | `gpu_busy_percent`, opcional |
| `read_cpu` | 278 | % de CPU (dos contadores: total e inactivo) |
| `read_pressure` | 308 | PSI de CPU, memoria y E/S |
| `read_swap_activity` | 333 | páginas de swap por segundo |
| `read_disk_latency` | 349 | ms por petición en discos físicos |
| `collect_sample` | 387 | **pública**: llena una muestra completa |
| `collect_init` | 408 | **pública**: busca sensores y toma una primera muestra para iniciar los contadores |

### `procs.h` / `procs.c` — programas (30 + 235 líneas)

Tabla fija `table[1024]` de `struct program`, una fila por nombre.

| Función | Línea | Qué hace |
|---|---|---|
| `find_or_add` | 36 | fila de un programa; lo agrega en un hueco si es nuevo |
| `clean_name` | 56 | cambia `, ; =` y no imprimibles por `_` |
| `read_process` | 66 | lee `/proc/<pid>/stat` y suma al programa |
| `update_programs` | 110 | % CPU de cada programa y, si aprende, su promedio |
| `procs_scan` | 137 | **pública**: recorre `/proc` |
| `procs_ranking` | 170 | **pública**: los N con más exceso, ordenados |
| `procs_usage` | — | **pública**: CPU y RAM actuales de un programa (`vigia top`) |
| `procs_save` / `procs_load` | 200 / 210 | **públicas**: `programs.state` |

Ya no existen `procs_top_cpu` ni `procs_top_mem`: el culpable es el
primero de `procs_ranking`.

### `baseline.h` / `baseline.c` — el modelo (105 + 313 líneas)

**El archivo central de la materia.** Tablas al inicio: `sigma_floor`
(línea 31) y `default_weight` (línea 68), con la explicación de cada peso.

| Función | Línea | Pública | Qué hace |
|---|---|---|---|
| `model_defaults` | 88 | sí | método max, α 0.3, k 5, pesos de la tabla |
| `method_name` | 96 | sí | `METHOD_WEIGHTS` → `"weights"` |
| `set_weights` | 106 | no | `"psi_cpu_pct=1,cpu_pct=0.1"` → pesos |
| `model_option` | 131 | sí | aplica `-m`, `-t`, `-a` o `-w` (daemon y replay) |
| `baseline_init` | 152 | sí | baseline vacía con esos ajustes |
| `baseline_threshold` | 158 | sí | **único lugar** de la fórmula `2` / `μ_I + k·σ_I` |
| `welford` | 171 | no | un paso de Welford (media y varianza al vuelo) |
| `std_dev` | 179 | no | `√(M2/(n−1))` |
| `smooth` | 185 | no | `z` y EWMA de una métrica |
| `score` | 200 | no | `D`, `I`, sus causas y la ganancia de una muestra |
| `baseline_calibrate` | 243 | sí | **único lugar** del calendario de calibración (dos mitades) |
| `hold` | 282 | no | histéresis: cambia de estado tras 5 muestras seguidas |
| `baseline_judge` | 294 | sí | juzga una muestra de monitoreo |

Macros para las opciones compartidas: `MODEL_OPTIONS` (`"m:t:a:w:"`) y
`MODEL_USAGE` (texto de ayuda), en `baseline.h`.

### `attribution.h` / `attribution.c` — el porqué (48 + 182 líneas)

| Elemento | Línea | Qué hace |
|---|---|---|
| `enum group`, `group_of` | 29 / 31 | métrica → grupo: CPU, calor, memoria u otro |
| `fixed_reason[]` | 46 | la razón de cada métrica del grupo "otro" |
| `reason_name` / `reason_from_name` | 59 / 64 | razón ↔ texto del CSV |
| `blame_top` | 74 | culpa al primero de la lista si supera el mínimo |
| `remember_culprit` | 90 | en la cola del episodio, sigue culpando al mismo programa |
| `attribute` | 104 | **pública**: las reglas (un solo `switch` por grupo) |
| `plain_text[]`, `explanation_text` | 148 / 162 | frase para personas |

### `record.h` / `record.c` — formatos compartidos (88 + 87 líneas)

Todo lo que el daemon escribe y el CLI lee está aquí, así no pueden
desincronizarse.

| Elemento | Qué es |
|---|---|
| `DEFAULT_STATE_DIR`, `STATUS_FILE`, … | nombres y rutas de archivos |
| `HISTORY_*`, `RECORD_MAX`, `REC_SAMPLE`, `REC_BASELINE` | formato del historial cifrado |
| `enum COL_*`, `BASELINE_COLS` | columnas del CSV |
| `record_header` | escribe el encabezado del CSV |
| `programs_parse` | lee la columna `programs` (lo usan `report` y `top`) |
| `struct status`, `status_write` (19), `status_read` (46) | el archivo `status` |
| `public_key_read` (75) | lee `public.key` (hexadecimal) |

### `storage.h` / `storage.c` — guardar (32 + 221 líneas)

Solo lo usa el daemon.

| Función | Línea | Qué hace |
|---|---|---|
| `storage_open` | 34 | libsodium, clave pública, rotación a 64 MB, abrir historial |
| `storage_close` | 69 | cerrar |
| `storage_append` | 76 | `crypto_box_seal` + `[2 bytes tamaño][cifrado]` |
| `begin_write` / `end_write` | 106 / 117 | escritura atómica (`.tmp` + `rename`) |
| `baseline_save` / `baseline_load` | 135 / 149 | `baseline.state` |
| `programs_save` / `programs_load` | 184 / 194 | `programs.state` |
| `status_save` / `status_load` | 206 / 216 | `status` (vía `record.c`) |

### `vigiad.c` — el daemon (417 líneas)

| Función | Línea | Qué hace |
|---|---|---|
| `on_signal` | 64 | Ctrl+C / `systemctl stop` → `running = 0` |
| `usage`, `parse_options` | 74 / 90 | opciones → `struct options` |
| `format_baseline` | 129 | columnas `μ,σ` de la fila CSV |
| `format_row` | 146 | la fila CSV de una muestra |
| `print_baseline` | 190 | la baseline en el journal |
| `report_changes` | 206 | "ALERT", "back to normal", "better" |
| `start` | 235 | abrir salidas, cargar baseline guardada, primeras lecturas |
| `wait_next_tick` | 292 | dormir hasta la hora exacta siguiente |
| `update_status` | 308 | estado y totales para el archivo `status` |
| `baseline_ready` | 337 | fin de la calibración: mostrar y guardar |
| `take_sample` | 350 | **una muestra**: medir, juzgar, explicar, guardar |
| `stop` | 393 | cerrar |
| `main` | 401 | la historia completa |

### `replay.c` — reprocesar (184 líneas)

| Función | Línea | Qué hace |
|---|---|---|
| `read_header` | 38 | encuentra cada columna por nombre |
| `row_sample` | 60 | fila CSV → `struct sample` |
| `next_row`, `is_calibration` | 70 / 80 | leer filas |
| `count_calibration` | 87 | 1.ª pasada: cuántas filas de calibración |
| `replay` | 99 | 2.ª pasada: `baseline_calibrate` / `baseline_judge` |
| `main` | 134 | opciones (`model_option`) y archivos |

---

## 4. La herramienta del usuario (`src/cli/`)

`cli.h` (68 líneas) declara lo que comparten. Cada archivo es un tema:

| Archivo | Líneas | Funciones | Tema |
|---|---|---|---|
| `main.c` | 116 | `key_path`, `state_path`, `user_path`, `xdg_dir`, `default_dirs`, `usage`, `main` | carpetas y despacho del comando |
| `ui.c` | 111 | `init_colors`, `color_of_index`, `color_of_z`, `section`, `bar`, `gauge`, `format_time`, `format_duration` | lo que se ve en la terminal |
| `system.c` | 84 | `make_dirs`, `run` (fork + exec), `send_notification` | pedirle cosas al sistema |
| `keys.c` | 206 | `read_password`, `derive_key`, `new_password`, `write_secret_file`, `write_public_file`, `cmd_init`, `load_keys` | claves y contraseña |
| `history.c` | 145 | `read_history_file`, `read_history`, `count_commas`, `export_record`, `cmd_export` | descifrar y exportar |
| `top.c` | 387 | lectura: `set_periods`, `note_programs`, `note_baseline`, `history_record`; dibujo: `rule`, `format_value`, `value_cell`, `print_header`, `print_metrics`, `print_processes`, `keep_package`, `print_new`, `draw`; `cmd_top` | la tabla tipo `nvidia-smi` |
| `events.c` | 39 | `for_each_package_change` | paquetes del log de pacman (lo usan `report` y `top`) |
| `report.c` | 446 | lectura: `add_programs`, `new_episode`, `follow_episode`, `report_record`; eventos: `print_package_changes`, `print_service_changes`; impresión: `print_title`, `print_baseline_table`, `print_summary`, `print_programs`, `print_episode`, `print_episodes`, `cmd_report` | el reporte |
| `notify.c` | 232 | `load_status`, `cmd_status`, `memory_load/save`, `notify_change`, `notify_summary`, `cmd_notify` | estado y notificaciones |
| `boot.c` | 195 | `parse_boot_seconds`, `boot_stats`, `boot_recorded`, `record_boot`, `print_slowest_services`, `print_boot_history`, `cmd_boot` | tiempo de arranque |

**Cómo fluye `vigia report`:** `main.c` → `cmd_report` → `read_history`
(`history.c`, pide la contraseña con `load_keys` de `keys.c`) → por cada
registro llama a `report_record` → al final imprime con las funciones
`print_*`, que usan `bar`, `gauge` y colores de `ui.c`.

**Puntero a función:** `read_history(record_fn fn, void *ctx)` recibe la
función que se aplica a cada registro. `export` pasa `export_record`,
`report` pasa `report_record`. Así el descifrado se escribe una sola vez.

---

## 5. Otros archivos

| Archivo | Qué hace |
|---|---|
| `tools/loadgen.c` | carga artificial: `cpu`, `mem`, `thrash` |
| `scripts/demo.sh` | el experimento completo (`make demo`) |
| `scripts/plot.py` | la gráfica |
| `scripts/compare.py` | tabla de métodos con `vigia-replay` |
| `scripts/install.sh` | instala el servicio (sudo) |
| `systemd/*` | servicio endurecido y timers de notificación |
| `compile_flags.txt` | `-Isrc` para el editor |
