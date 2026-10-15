# Rendimiento

## v0.9.3: visor sin esperas y simulación fluida

Medido en Linux con la placa sintética grande (Release, 2 núcleos; con más núcleos los
mosaicos llegan antes).

### Visor 2D (Preparar, Operaciones)

En 0.9.2 la vista se guardaba como **una sola imagen** del tamaño de la pantalla. Al
desplazar o ampliar se estiraba esa imagen y solo se volvía a dibujar al soltar. Por eso
había bordes vacíos y zonas borrosas durante un segundo. Además, dibujarla era lento:
Qt rellena cada capa como un único camino enorme y, cuando ocupa toda la imagen, la parte
en franjas y recorre todas las aristas en cada una (40–75 ms por capa).

Ahora (`src/app/ui/ViewerTiles.*`):

* La geometría se convierte **una vez** en polígonos con un índice por zonas, en otro hilo.
  La colocación de la placa, los colores y la selección no obligan a recalcularla.
* La vista se dibuja en **mosaicos de 256 × 256 píxeles a la escala exacta**, en varios hilos.
  Cada mosaico solo recorre lo que cae en él.
* **Desplazar** reutiliza los mosaicos ya hechos (más un anillo alrededor, preparado de
  antemano). Solo se dibujan los que entran.
* **Ampliar o alejar**: mientras llegan los mosaicos nítidos, en su sitio se ve el nivel
  anterior escalado o una vista general de toda la placa. Nunca queda un hueco vacío.
  Las escalas siguen una rejilla fija (pasos de ~2 %): al volver a una escala ya vista,
  sus mosaicos siguen guardados.
* El fondo del área de máquina y del material se rellena con el color ya mezclado (opaco), y
  la rejilla con rectángulos de 1 px: repintar con todo guardado pasó de 13,7 ms a 3,5 ms.

| | 0.9.2 | 0.9.3 |
|---|---|---|
| Arrastrar la vista (Operaciones), coste por fotograma | 14,8 ms | 6,8 ms |
| Parte nítida mientras se arrastra | 0 % hasta soltar (y 140 ms + dibujo completo) | 93 % de media |
| Alejar (8 pasos de rueda) | borroso hasta soltar | 88 % nítido durante el gesto; nítido al terminar |
| Cambiar la operación seleccionada | se redibuja todo (~200 ms) | se redibujan los mosaicos a la vista, en paralelo |

### Simulación

* **Textos que cambian en cada fotograma** (línea, X/Y/Z, avance, estado, tiempo). Cada `setText()`
  de Qt recolocaba la ventana entera, incluidas las etiquetas con formato. Ahora van dentro
  de un contenedor que no propaga el cambio (`GeometryShield`), y durante la reproducción se
  actualizan ~10 veces por segundo, igual que la línea resaltada del G-code. La vista y la línea
  de tiempo siguen en cada fotograma; la línea de tiempo solo repinta alrededor del cabezal.
* **Solo se repinta lo que cambia** (cámara fija): la herramienta, los textos y las celdas
  cortadas. Las ventanas superpuestas (G-code, botones) ya no se repintan en cada fotograma,
  salvo que la herramienta pase por debajo.
* **El detalle fino** (celdas más finas al acercarse) **se calcula en otro hilo**. Antes se
  volvía a simular todo el trabajo en la zona a la vista, en el hilo de la interfaz, y producía
  tirones de 50–90 ms al acercarse o al seguir la herramienta. Lo cortado mientras tanto se
  aplica al recibirlo.
* **Corte del material por filas**: en cada fila solo se recorre el tramo que toca la
  herramienta. Antes se recorría todo el rectángulo envolvente del movimiento, casi vacío en
  los tramos diagonales largos.
* **Trayectorias**: se agrupan por color y se dibujan de una vez (antes, un cambio de pluma por
  tramo). En planta la imagen guardada tiene un tercio de margen, así que desplazar o seguir la
  herramienta no la vuelve a dibujar en cada fotograma.
* **3D**: la placa se dibuja como una sola pieza en perspectiva. Solo se divide cuando parte de
  ella queda detrás de la cámara; antes eran siempre 256 piezas al seguir la herramienta.
* Reproducción a **~60 fotogramas por segundo** (antes 30).

| Vista (reproducción ×25) | 0.9.2 fps · dibujo medio · peor | 0.9.3 fps · dibujo medio · peor |
|---|---|---|
| Planta, placa entera | 43 · 2,5 ms · 7 ms | 68 · 2,2 ms · 6 ms |
| Planta, seguir herramienta | 39 · 4,7 ms · 12 ms | 69 · 4,7 ms · 9 ms |
| 3D, placa entera | 43 · 6,8 ms · 16 ms | 73 · 6,1 ms · 13 ms |
| 3D, seguir herramienta | 43 · 14,3 ms · 26 ms | 59 · 13,9 ms · 24 ms |

Los tirones al rehacer el detalle fino (50–90 ms en 0.9.2) ya no ocurren en el hilo de la
interfaz.

### Compilación Debug

Además del núcleo, ahora también se compilan con `-O2` en Debug los archivos de dibujo:
`ViewerTiles.cpp`, `SimulationView.cpp`, `Render3D.cpp` y `PcbViewer3D.cpp`. Los controla la
opción `ADZA_OPTIMIZE_CORE_IN_DEBUG`. Aun así, en Windows la configuración *Debug* usa las
bibliotecas de Qt sin optimizar (`Qt6Guid.dll`…), y todo el dibujo de Qt es varias veces más
lento. Para trabajar con la aplicación use **Release** o **Profile**.

## v0.9.2

Revisión de las partes lentas del programa. Medido con una placa sintética grande
(cientos de pistas y pads, ~1500 taladros) en Linux, compilación Release, salvo donde se indica.

### Qué era lento y qué se cambió

| Parte | Causa | Cambio | Antes | Después |
|---|---|---|---|---|
| Visor 2D (Preparar, Operaciones) | Cada repintado volvía a dibujar toda la geometría: al mover el ratón, al hacer zoom o al pasar por encima | La imagen de las capas se dibuja **una vez, en segundo plano**, y se guarda. Al mover o hacer zoom se reutiliza (escalada) y se redibuja nítida al soltar | 260 ms por repintado (capas) y 156 ms (operaciones) | ~20 ms; mover el ratón 0,1 ms |
| Cargar la placa / cambiar material | Se rehacían a la vez las texturas de la simulación | Las texturas se hacen al pintar la vista y **en paralelo** (varios núcleos) | 304 ms | 53 ms |
| Envío del programa (Dispositivo) | La tabla del programa recalculaba el alto de todas las filas en cada línea enviada (crece con el cuadrado del número de líneas) | Filas de alto fijo | 57 000 millones de instrucciones en 3 s de envío | 1 360 millones (unas 40 veces menos) |
| Estado de la máquina (5 veces por segundo) | Se buscaban etiquetas por nombre en toda la ventana | Se guardan al crearlas | 46 % del tiempo de cada actualización | despreciable |
| Reproducción de la simulación | Sombra de las ventanas flotantes (efecto gráfico de Qt que se recalcula en cada fotograma) | Sin sombra (el borde basta) | ~24 % del tiempo de dibujo | 0 |
| Compilación *Debug* | El núcleo (CAM, simulación, Gerber) iba sin optimizar | `ADZA_OPTIMIZE_CORE_IN_DEBUG` (ON): el núcleo se compila con `-O2` también en Debug | Generar 2,2 s · simular 640 ms · cargar trabajo 632 ms | 0,9 s · 324 ms · 265 ms |

### Pantallas bajas (corregido en 0.9.2)

* **Dispositivo** pedía más de 1000 px de alto. En una pantalla de 1080 px, con el panel de
  mensajes, no cabía y Qt encimaba los botones de *Mover* y de *Cero de trabajo*. Ahora:
  * los ceros van en una rejilla 2 × 2 más «Z con sonda»;
  * Desbloquear / Montar sonda / Montar herramienta van en una fila;
  * Estado y Mover, la columna de máquinas y la pestaña Correcciones **se desplazan**
    si no caben, en vez de comprimirse.
* **Operaciones**: el resumen del trabajo también se desplaza.
* Alto mínimo de la ventana: de 1010 px a ~505 px.
* **Panel de mensajes**: ya no se puede arrastrar fuera de la ventana ni dejar flotando, tiene
  una altura mínima y, si se cierra, vuelve con *Ver → Panel de mensajes*. La disposición
  guardada de versiones anteriores se descarta una vez.

### Recomendación

Use la configuración **Release** o **Profile** de Qt Creator para trabajar. *Debug* deja la
interfaz de Qt sin optimizar y es varias veces más lenta.

## Pendiente

* Cambiar entre tema claro y oscuro tarda ~1,7 s (se recalcula la hoja de estilos de todos los controles).
* Arranque ~0,7 s.
