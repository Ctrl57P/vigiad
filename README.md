# Vigia

Proyecto final de Modelado y Simulación.

- **Alumno:** Cristian López García
- **Carrera:** Tecnologías para la Información en Ciencias
- **Materia:** Modelado y Simulación
- **Ciclo:** 2027-1

## ¿Por qué decidí hacer este proyecto?

Quería hacer un proyecto con bases que realmente entendiera y que fuera
posible terminar.

También quería monitorear el rendimiento de mi computadora y averiguar por
qué a veces funciona más lento o más rápido. Y si algún día se mete un
programa malicioso que esté usando recursos a escondidas, poder detectarlo
a tiempo.

## ¿Qué es Vigía?

Es un programa que corre en segundo plano en Linux (un daemon). Primero
aprende cómo se comporta la computadora cuando está normal, y después avisa
cuando algo se sale de lo normal y dice qué fue.

## ¿Qué mide?

- Temperatura del CPU
- Uso de la RAM y del swap
- Uso del CPU
- Presión del CPU, la memoria y el disco (PSI): cuánto tiempo se quedan
  esperando los programas por esos recursos
- Latencia: cuánto tarda el sistema en responder
- Si el procesador está limitando su frecuencia (throttling)
- Qué tan lleno está el disco y cuánto tarda en responder
- Cuánto CPU y RAM usa cada programa, comparado con lo que usa normalmente

Con estas mediciones saco un promedio de cómo está el sistema cuando todo
va bien. A eso le llamo la **baseline**.

## La matemática

**1. Calibración.** Con la computadora en reposo, saco el promedio $\mu$ y la
desviación estándar $\sigma$ de cada medición.

**2. Qué tan lejos está de lo normal.**

$$z = \frac{x - \mu}{\sigma}$$

Si $z = 0$, la medición está igual que siempre. Si $z = 3$, está 3
desviaciones estándar arriba de lo normal.

**3. Suavizado.** Las mediciones brincan mucho, así que mezclo la medición
nueva con las anteriores para que un pico aislado no cuente:

$$s_t = 0.3 \cdot z_t + 0.7 \cdot s_{t-1}$$

**4. Índice de degradación.** Me quedo con la medición que esté peor. Esa
es la causa probable.

$$D = \max(0,\ s_1,\ s_2,\ \dots,\ s_n)$$

El 0 está para que el índice nunca sea negativo.

**5. Alerta.** Si $D \geq 2$ durante 5 mediciones seguidas, avisa. Para
quitar la alerta, $D$ tiene que estar abajo de 2 otras 5 mediciones seguidas.

Un detalle: con la computadora en reposo, $\sigma$ sale casi cero y cualquier
cambio pequeño daría una $z$ enorme. Por eso le puse un valor mínimo a
$\sigma$ (por ejemplo 2 % para el CPU y 2 °C para la temperatura).

### Índice con pesos (retroalimentación del profesor)

El problema del índice $D$ es que si compilo algo y el CPU se pone al 100 %,
avisa aunque la computadora esté funcionando bien. El profesor me sugirió
combinar las mediciones con pesos y comparar contra lo normal de ese índice.

**6. Índice con pesos.** Cada medición tiene un peso $w_i$:

$$I = \sum_i w_i \cdot \max(0,\ s_i)$$

Les di más peso a las que miden **espera** (presión del CPU y la memoria
pesan 1, la latencia 0.8), porque eso es lo que se siente como lentitud.
El uso del CPU y de la RAM pesa muy poco (0.02): que la computadora
trabaje mucho no quiere decir que esté lenta.

**7. Límite.** La calibración se divide en dos mitades. En la primera saco
$\mu$ y $\sigma$ de cada medición; en la segunda saco el promedio $\mu_I$ y
la desviación $\sigma_I$ del índice. Avisa si

$$I \geq \mu_I + k \cdot \sigma_I \qquad (k = 5)$$

durante 5 mediciones seguidas, igual que antes.

Los dos métodos siguen en el programa y se pueden comparar con la misma
grabación (`vigia-replay`).

## Prueba

![Gráfica del experimento de demostración](docs/demo.png)

Dejé la computadora en reposo para calibrar y luego le metí cuatro cargas
a propósito. La idea no es solo ver si avisa, sino si sabe cuándo **no**
avisar:

| Carga | ¿Debería avisar? | Con pesos | Con el máximo $D$ |
|---|---|---|---|
| CPU al 100 % en los 16 núcleos | caso dudoso | avisó a los 7 s | avisó a los 5 s |
| 8 GB de RAM ocupados sin usarlos | no | no avisó ✓ | avisó ✗ |
| Uso intenso normal (8 de 16 núcleos, como compilar) | no | no avisó ✓ | avisó ✗ |
| Degradación real (CPU saturado + un programa sin memoria suficiente) | sí | avisó a los 4 s ✓ | avisó a los 4 s ✓ |

Con pesos no hubo ninguna alerta falsa; con el máximo hubo 3. En las alertas
dijo que la causa era el CPU y señaló al programa `loadgen`, que es el que
usé para generar la carga. La tabla completa, con otros valores de $k$ y de
pesos, está en [docs/comparacion.md](docs/comparacion.md).

## Privacidad

Vigía no usa internet. El historial se guarda **cifrado** (con la librería
libsodium): el daemon puede escribirlo pero no leerlo, y solo yo lo abro con
una contraseña propia, distinta a la de `sudo`.

## Compilación y arranque

El daemon está hecho en C y se compila con optimizaciones para el
procesador de la computadora donde va a correr, para que sea lo más ligero
posible (usa unos 3 MB de RAM). Necesita `libsodium`.

```sh
make
make demo
# corre la prueba (como 9 minutos sin usar la computadora)
```

Para la gráfica se necesita Python con `matplotlib`.

Vigía arranca solo al prender la computadora como un servicio de systemd:

```sh
./build/vigia init            # crea las claves y pide la contraseña
sudo ./scripts/install.sh     # instala y arranca el servicio
./build/vigia status          # cómo está el sistema ahora
./build/vigia top -l 2        # tabla en vivo, como nvidia-smi (pide la contraseña)
./build/vigia report          # reporte completo (pide la contraseña)
```

`vigia top` muestra en una sola pantalla cada medición ahora, su promedio
de hoy, de ayer y de la semana pasada, y su valor normal; los colores dicen
qué tan lejos está de lo normal. Abajo están los programas que más usan el
CPU y lo nuevo de los últimos 7 días (programas y paquetes).

## Más detalles

- [docs/TECNICO.md](docs/TECNICO.md): todas las opciones, las métricas, la
  instalación y los resultados completos.
- [docs/reconstruccion/FUNCIONAMIENTO.md](docs/reconstruccion/FUNCIONAMIENTO.md):
  cómo funciona por dentro, paso a paso.
- [docs/reconstruccion/MAPA.md](docs/reconstruccion/MAPA.md): qué hace cada
  archivo y cada función del código.

## Lo que falta

- Probarlo varios días con uso normal, no solo unos minutos
- Que la baseline se vaya ajustando con el tiempo (hoy se calcula una vez)
- Probar la medición de la GPU (mi computadora no la publica)

## Licencia

MIT. Ver [LICENSE](LICENSE).
