# Ejemplo: una semana simulada

> **Estos datos son inventados.** Ninguna computadora los midió: los generó
> [`scripts/simular_semana.py`](../../scripts/simular_semana.py) para mostrar
> cómo se ve una semana de Vigía sin tener que instalarlo y esperar siete
> días. Lo que **sí es real** es la reacción del modelo: las mediciones
> inventadas pasaron por `vigia-replay`, que usa el mismo código del daemon
> (`baseline.c`), con el método de pesos y $k = 5$.
>
> La prueba con uso real de varios días sigue pendiente (ver "Lo que falta"
> en el [README principal](../../README.md)).

## La semana

Una laptop de 4 núcleos, del lunes 23 al domingo 29 de noviembre de 2026.
Se usa más en la tarde, menos el fin de semana, y de noche está apagada.
Una medición por minuto (6,240 en total); la primera hora es la calibración.

Durante la semana pasan cinco cosas a propósito:

| Día | Qué pasa | Programa | ¿Debería avisar? | ¿Avisó? |
|---|---|---|---|---|
| Lun 17:00 | Compilar con la mitad de los núcleos (40 min) | `cc1` | no | no ✓ |
| Mar 16:00 | Navegador con muchas pestañas, la RAM llega a 86 % (1 h 30 min) | `firefox` | no | no ✓ |
| Mié 20:00 | CPU al 100 % y se calienta hasta limitar su frecuencia (40 min) | `ffmpeg` | caso dudoso | sí, presión de CPU |
| Jue 13:00 | Se acaba la RAM y el sistema usa swap (25 min) | `python3` | sí | sí, presión de memoria ✓ |
| Vie 10:00 | Respaldo pesado al disco (20 min) | `rsync` | sí | sí, presión de E/S ✓ |
| Sáb–Dom | Uso normal; las descargas llenan el disco de 49 % a 53 % | — | no | no ✓ |

**Resultado con pesos:** 3 alertas, todas durante una de las situaciones, y
en cada una señaló la causa y el programa correctos. Ninguna alerta falsa.

**Con el método anterior (el máximo $D$)**, la misma semana da 34 alertas:
7 durante las situaciones y 27 sin ninguna carga cerca, casi todas porque la
RAM sube y baja unos puntos durante el día. Ojo: este número depende mucho
de cómo inventé la RAM, así que sirve para ilustrar el problema, no para
medirlo.

## Cómo se vería `vigia top`

Así se vería la pantalla en dos momentos de la semana. Es el mismo formato
que `vigia top`; donde normalmente dice `vigiad: active` aquí dice
`SIMULADO`. La columna "Last week" está vacía porque la semana anterior no
existe.

**Jueves 13:15, durante la alerta:** el índice (51.76) está muy arriba de su
límite (2.69). La RAM está al 97.5 % contra 61.4 % normal, la presión de
memoria pasó de 0 a 23 % y la latencia subió de 126 µs a 845 µs. Arriba de
los procesos está `python3` con 7.3 GB.

```
+--------------------------+--------------------------+------------------------+
| VIGIA   SIMULADO   method: weights   alerts: 2              2026-11-26 13:15 |
+--------------------------+--------------------------+------------------------+
| State   SLOWER           | Index   51.76 / 2.69     | Boot avg  no data      |
+--------------------------+--------------------------+------------------------+
| Metric                   Now      Today  Yesterday  Last week     Normal     |
| CPU usage             27.9 %     14.4 %     18.6 %          -     10.5 %     |
| CPU pressure           0.4 %      0.3 %      1.2 %          -      0.3 %     |
| RAM usage             97.5 %     66.1 %     66.7 %          -     61.4 %     |
| memory pressure       23.3 %      1.3 %      0.0 %          -      0.0 %     |
| I/O pressure          16.6 %      2.3 %      1.5 %          -      1.1 %     |
| CPU temperature       53.0 C     47.8 C     49.4 C          -     45.9 C     |
| wake-up latency       845 us     150 us     114 us          -     126 us     |
| disk space            49.0 %     49.0 %     49.0 %          -     49.0 %     |
+------------------------------------------------------------------------------+
| Processes                                               CPU %        RAM MB  |
|  python3                                                 35.0          7300  |
|  firefox                                                 18.0          1450  |
|  gnome-shell                                              6.0           380  |
|  code                                                     4.0           620  |
|  vigiad                                                   0.3             6  |
+------------------------------------------------------------------------------+
```

**Domingo 21:00, todo normal:** el índice (0.97) está abajo del límite.
Todas las mediciones están cerca de lo normal, menos el disco, que subió de
49 % a 53 % con las descargas del sábado; por sí solo eso no es lentitud,
así que no avisa.

```
+--------------------------+--------------------------+------------------------+
| VIGIA   SIMULADO   method: weights   alerts: 3              2026-11-29 21:00 |
+--------------------------+--------------------------+------------------------+
| State   NORMAL           | Index   0.97 / 2.69      | Boot avg  no data      |
+--------------------------+--------------------------+------------------------+
| Metric                   Now      Today  Yesterday  Last week     Normal     |
| CPU usage             11.8 %     12.9 %     12.2 %          -     10.5 %     |
| CPU pressure           0.1 %      0.3 %      0.3 %          -      0.3 %     |
| RAM usage             65.2 %     63.5 %     64.0 %          -     61.4 %     |
| memory pressure        0.0 %      0.0 %      0.0 %          -      0.0 %     |
| I/O pressure           3.6 %      1.5 %      1.4 %          -      1.1 %     |
| CPU temperature       46.5 C     47.1 C     46.9 C          -     45.9 C     |
| wake-up latency        58 us     115 us     115 us          -     126 us     |
| disk space            53.0 %     53.0 %     50.4 %          -     49.0 %     |
+------------------------------------------------------------------------------+
| Processes                                               CPU %        RAM MB  |
|  firefox                                                 18.0          1450  |
|  gnome-shell                                              6.0           380  |
|  code                                                     4.0           620  |
|  vigiad                                                   0.3             6  |
+------------------------------------------------------------------------------+
```

Los procesos y sus números también son inventados: `vigia-replay` no mide
programas, solo recalcula el índice.

## La semana completa

![Gráfica de la semana simulada](semana-simulada.png)

- Las franjas amarillas son las cinco situaciones.
- En el índice con pesos (penúltimo panel) solo tres picos pasan la línea
  punteada, y son las tres alertas, con su causa y programa.
- En el índice máximo (último panel) la curva pasa la línea de 2 una y otra
  vez, aunque no esté pasando nada.

## Archivos

| Archivo | Qué es |
|---|---|
| [`semana-simulada.csv`](semana-simulada.csv) | Las 6,240 mediciones, con el índice y las alertas |
| [`semana-simulada-eventos.csv`](semana-simulada-eventos.csv) | Cuándo empieza y termina cada situación |
| [`semana-simulada-top.txt`](semana-simulada-top.txt) | Las dos pantallas de `vigia top` |
| [`semana-simulada.png`](semana-simulada.png) | La gráfica |

Para generarlo otra vez (da los mismos resultados, porque usa siempre la
misma semilla):

```sh
make
python3 scripts/simular_semana.py
python3 scripts/plot.py data/ejemplo/semana-simulada.csv \
    data/ejemplo/semana-simulada-eventos.csv data/ejemplo/semana-simulada.png \
    "--title=Vigía: una semana SIMULADA (datos inventados, alertas del modelo real)"
```
