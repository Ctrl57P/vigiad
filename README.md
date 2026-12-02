# Vigia

Proyecto final de Modelado y Simulación.

- **Alumno:** Cristian López García
- **Carrera:** Tecnologías para la Información en Ciencias
- **Materia:** Modelado y Simulación
- **Ciclo:** 2027-1
- **IA Usada:** Claude Opus 5.5 - Esfuerzo medio

## ¿Por qué decidí hacer este proyecto?

Quería hacer un proyecto con bases que realmente entendiera y que fuera
posible terminar.

También quería monitorear el rendimiento de mi computadora y averiguar por
qué a veces funciona más lento o más rápido. Y si algún día se mete un
programa malicioso que esté usando recursos a escondidas, poder detectarlo
a tiempo.

## ¿Qué es Vigía?

Es un programa para Linux que se queda corriendo en segundo plano (a eso se
le llama *daemon*). Funciona en dos partes:

1. **Aprende.** La primera hora mide cómo se comporta mi computadora
   cuando todo está bien.
2. **Vigila.** Después compara cada medición con eso. Si algo se sale de
   lo normal, me avisa y me dice qué fue y qué programa lo causó.

## ¿Qué mide?

- **Uso del CPU y de la RAM:** qué tanto se están usando.
- **Temperatura del CPU.**
- **Espera:** cuánto tiempo se quedan los programas esperando su turno
  para usar el CPU, la memoria o el disco. Linux lo llama *presión* (PSI).
  Para mí es la medición más importante, porque eso es lo que se siente
  como "la compu está lenta".
- **Tiempo de respuesta:** cuánto tarda el sistema en reaccionar (latencia).
- **Swap:** cuando se acaba la RAM, Linux usa el disco como RAM extra, que
  es mucho más lento.
- **Si el procesador se frena solo** para no calentarse (throttling).
- **El disco:** qué tan lleno está y cuánto tarda en responder.
- **Cada programa:** cuánto CPU y RAM usa comparado con lo que usa siempre.

## Cómo decide si algo anda mal

La idea es sencilla: **comparo cada medición con lo normal y aviso si se
aleja demasiado.** Para hacerlo uso estadística básica:

**1. Aprender lo normal.** Durante la calibración saco el promedio $\mu$
de cada medición y qué tanto suele variar (la desviación estándar
$\sigma$). Por ejemplo: mi CPU normalmente está al 3 % y varía unos 2 %.

**2. ¿Qué tan raro es el valor de ahora?** Lo convierto a "cuántas
desviaciones está lejos de lo normal":

$$z = \frac{x - \mu}{\sigma}$$

Si $z = 0$, está igual que siempre. Si $z = 3$, está bastante más alto de
lo normal.

**3. Ignorar picos sueltos.** Las mediciones brincan mucho, así que mezclo
la nueva con las anteriores. Así un pico de un segundo no cuenta, pero
algo que dura sí:

$$s_t = 0.3 \cdot z_t + 0.7 \cdot s_{t-1}$$

**4. Juntar todo en un número.** Sumo todas las mediciones, pero cada una
con un peso $w_i$ según qué tanto importa:

$$I = \sum_i w_i \cdot \max(0,\ s_i)$$

Las de **espera** pesan mucho (1) y el uso del CPU y la RAM pesa muy poco
(0.02). ¿Por qué? Porque si compilo algo, el CPU se pone al 100 % pero la
computadora sigue funcionando bien. Que trabaje mucho no quiere decir que
esté lenta. Lo que sí se siente lento es cuando los programas tienen que
esperar.

**5. Avisar.** Si $I$ pasa su límite durante 5 mediciones seguidas, avisa.
El límite también lo aprende en la calibración:

$$I \geq \mu_I + 5 \cdot \sigma_I$$

Y para quitar la alerta, $I$ tiene que bajar otras 5 mediciones seguidas.

Un detalle: con la computadora sin hacer nada, $\sigma$ sale casi cero y
cualquier cambio chiquito parecería enorme. Por eso le puse un mínimo (por
ejemplo 2 % para el CPU y 2 °C para la temperatura).

### Por qué uso pesos (sugerencia del profesor)

Mi primera versión era más simple: tomaba la medición que estuviera peor,

$$D = \max(0,\ s_1,\ s_2,\ \dots,\ s_n)$$

y avisaba si $D \geq 2$. El problema es que avisaba cada vez que compilaba
algo, aunque la compu estuviera bien. El profesor me sugirió combinar las
mediciones con pesos, y así quedó el paso 4. Dejé los dos métodos en el
programa para poder compararlos.

## La prueba

![Gráfica de la prueba](docs/demo.png)

La hice en mi laptop (4 núcleos y 3.5 GB de RAM). Dejé la computadora sin
usar 2 minutos para que aprendiera lo normal, y luego le metí cuatro cargas
a propósito. No solo quería ver si avisa, sino si sabe cuándo **no**
avisar:

| Lo que hice | ¿Debería avisar? | Con pesos | Método anterior |
|---|---|---|---|
| Puse el CPU al 100 % | caso dudoso | avisó a los 37 s | avisó a los 5 s |
| Ocupé RAM sin usarla | no | no avisó ✓ | avisó ✗ |
| Usé la mitad del CPU, como al compilar | no | no avisó ✓ | avisó ✗ |
| Saturé el CPU y dejé un programa sin memoria | sí | avisó a los 5 s ✓ | avisó a los 5 s ✓ |

Con pesos acertó en las cuatro. Con el CPU al 100 % tardó 37 s en avisar,
porque al principio la compu aguantaba bien y los programas casi no
esperaban; es un caso dudoso, así que cualquiera de las dos está bien. En
las alertas dijo bien la causa (el CPU) y el programa (`loadgen`, el que
usé para generar la carga).

No fue perfecto: hubo **una alerta de más**, de 7 s, justo después de la
última carga. Fue el disco: la compu estaba regresando a la RAM lo que
había mandado al swap. El método anterior estuvo peor: avisó 2 veces sin
razón y pasó 133 s en alerta de más.

Hice más pruebas con otros valores, están en
[docs/comparacion.md](docs/comparacion.md). La gráfica completa, con todas
las mediciones, está en [docs/demo-completa.png](docs/demo-completa.png).

## Cómo se ve

Hice un comando que muestra todo en una sola pantalla:

```sh
./build/vigia top        # una vez
./build/vigia top -l 2   # se actualiza cada 2 segundos
```

Así se ve con el CPU al 100 % (recortado):

```
+------------------------------------------------------------------------------+
| VIGIA   vigiad: active   method: weights   alerts: 1        2026-11-30 01:24 |
+--------------------------+--------------------------+------------------------+
| State   SLOWER           | Index   7.46 / 2.55      | Boot avg  60.8 s (43)  |
+--------------------------+--------------------------+------------------------+
| Metric                   Now      Today  Yesterday  Last week     Normal     |
| CPU usage            100.0 %     17.3 %          -          -      2.5 %     |
| CPU pressure           3.9 %      1.3 %          -          -      0.3 %     |
| RAM usage             14.2 %     13.7 %          -          -     14.0 %     |
| CPU temperature       52.9 C     37.4 C          -          -     35.7 C     |
| wake-up latency        57 us      60 us          -          -      61 us     |
| disk space            65.9 %     65.9 %          -          -     65.9 %     |
+------------------------------------------------------------------------------+
| Processes                                               CPU %        RAM MB  |
|  loadgen                                               1549.7             2  |
|  vigiad                                                   2.0             6  |
+------------------------------------------------------------------------------+
```

- **Arriba:** dice SLOWER (más lento) porque el índice (7.46) pasó su
  límite (2.55).
- **En medio:** cada medición ahora, hoy, ayer, la semana pasada y lo
  normal. En la terminal salen de colores: verde si está bien, amarillo o
  rojo si se está alejando de lo normal.
- **Abajo:** los programas que más gastan. Aquí el culpable es `loadgen`.

## ¿Y mis datos?

Vigía no usa internet. Todo se guarda **cifrado** y solo yo lo puedo leer,
con mi propia contraseña. Si la olvido, no hay forma de recuperarlo.

## Cómo usarlo

Necesitas Linux, `gcc`, `make` y `libsodium` (y Python con `matplotlib`
para la gráfica). Se instalan así:

```sh
sudo dnf install gcc make libsodium-devel     # Fedora
sudo apt install gcc make libsodium-dev       # Ubuntu / Debian
sudo pacman -S gcc make libsodium             # Arch
```

Si te falta `libsodium`, `make` te avisa.

```sh
make                          # compila
make demo                     # la prueba de arriba (9 minutos sin usar la compu)
./build/vigia init            # crea tu contraseña
sudo ./scripts/install.sh     # lo deja corriendo siempre, como servicio
./build/vigia status          # ¿cómo está mi computadora?
./build/vigia top             # la pantalla de arriba
./build/vigia report          # el reporte completo
```

Algunas cosas que debes saber:

- `status` y `top` solo funcionan si ya instalaste el servicio.
- La primera hora Vigía está aprendiendo qué es lo normal, así que todavía
  no avisa nada. Mejor usa la compu tranquilo ese rato.
- Las notificaciones se activan aparte. `install.sh` te dice cómo al
  terminar (también está en [TECNICO.md](docs/TECNICO.md#instalarlo-como-servicio)).

Está hecho en C y usa unos 3 MB de RAM.

## Si quieres saber más

- [Cómo funciona](docs/reconstruccion/FUNCIONAMIENTO.md)
- [Qué hace cada archivo](docs/reconstruccion/MAPA.md)
- [Detalles técnicos](docs/TECNICO.md)
- [Todas las pruebas de métodos y pesos](docs/comparacion.md)
- [Ejemplo de una semana (datos inventados)](data/ejemplo/README.md)
- [El prompt que usé para hacer `vigia top`](docs/PROMPT.md)

## Licencia

MIT. Ver [LICENSE](LICENSE).
