# Ejemplo: una semana con Vigía

**Ojo: estos datos son inventados.** Todavía no he dejado Vigía corriendo
una semana entera, así que hice un script
([`simular_semana.py`](../../scripts/simular_semana.py)) que inventa las
mediciones de una semana. Lo que sí es real es lo que decide Vigía: pasé
esas mediciones por `vigia-replay`, que usa el mismo código que el daemon.

La idea es mostrar cómo se vería, sin tener que esperar 7 días.

## ¿Qué pasa en la semana?

Una laptop de 4 núcleos que se usa de día y se apaga de noche. Le metí cinco
cosas a propósito:

| Día | Qué pasa | ¿Debería avisar? | ¿Avisó? |
|---|---|---|---|
| Lunes | Compilo algo | no | no ✓ |
| Martes | Abro muchas pestañas en el navegador | no | no ✓ |
| Miércoles | El CPU al 100 % y se calienta | caso dudoso | sí |
| Jueves | Se acaba la RAM | sí | sí ✓ |
| Viernes | Hago un respaldo pesado al disco | sí | sí ✓ |
| Fin de semana | Uso normal | no | no ✓ |

Avisó 3 veces y ninguna fue falsa. En cada alerta dijo bien qué fue y qué
programa lo causó.

Con el método anterior (el máximo $D$) la misma semana da 34 alertas, y 27
de ellas sin que esté pasando nada. Eso es justo lo que me había señalado
el profesor.

## Así se ve `vigia top`

**Jueves 13:15, cuando se acaba la RAM.** Dice SLOWER, la RAM está al
97.5 % y el culpable es `python3`.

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

**Domingo 21:00, todo normal.** Dice NORMAL y todo está cerca de lo de
siempre.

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

"Last week" sale vacío porque no hay semana anterior. Los procesos también
son inventados.

## La gráfica

![Gráfica de la semana simulada](semana-simulada.png)

Las franjas amarillas son las cinco cosas que pasan. En el penúltimo panel
(con pesos) solo tres picos pasan la línea punteada: son las tres alertas.
En el último (el máximo) la línea se pasa a cada rato.

## Para generarlo otra vez

```sh
make
python3 scripts/simular_semana.py
```

Sale igual cada vez. Los datos quedan en
[`semana-simulada.csv`](semana-simulada.csv).
