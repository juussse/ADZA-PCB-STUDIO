# Adza PCB Studio

Aplicación de escritorio para preparar, simular y fabricar PCB por fresado con
CNC cartesianas (objetivo: reunir FlatCAM + Candle con una experiencia tipo
laminador moderno). Licencia MIT.

> **¿Dónde está cada cosa en el código?** Ver [`docs/MAPA_DEL_CODIGO.md`](docs/MAPA_DEL_CODIGO.md):
> qué hace cada archivo y dónde tocar para cambiar colores, botones, valores por defecto,
> operaciones o el G-code.

## Estado actual (v0.10.8)

| Área | Estado |
|---|---|
| Importación Gerber RS-274X/X2 | **Funcional y probada** (ver `docs/ETAPA_0_B_C.md`) |
| Importación Excellon | **Funcional y probada** |
| Archivos sueltos y ZIP (con subcarpetas) | **Funcional** |
| Detección de la función de cada capa + asignación manual | **Funcional** |
| Visor 2D: capas, color, opacidad, rejilla, área de máquina, zoom, ajuste, medición | **Funcional** |
| Perfiles de máquina guardados (JSON) con sondas de continuidad y 3D | **Funcional** |
| Vista superior e inferior (espejada) y vista previa 3D con espesor | **Funcional** |
| Placa de una o doble cara, espesor, cobre, material bruto y origen de trabajo | **Funcional** |
| Biblioteca de herramientas: fresa en V, fresa recta, broca, láser | **Funcional** |
| Proyecto `.adza` autocontenido (guardar/abrir) | **Funcional** |
| Interfaz al estilo de Bambu Studio: pestañas de flujo (Preparar, Operaciones, Simular, Dispositivo), tema azul marino claro u oscuro, modo simple o experto, sin logos (ver `docs/INTERFAZ.md`) | **Funcional** (primera versión, para ir ajustando) |
| Interfaz 0.7.1: iconos minimalistas, menú «Vista», panel lateral contraíble en riel con ventanas flotantes, «Añadir» con descripción y panel de parámetros con buscador, simulación a pantalla completa con ventana del G-code desacoplable y línea de tiempo por operación, columna de máquinas y ceros X0/Y0/XY0/Z0 | **Funcional** (máquina simulada) |
| Asistente rápido (una cara, doble cara, solo taladrar; calidad rápida/normal/fina), resumen del trabajo, línea de tiempo de la simulación, diálogo «Enviar a la CNC» | **Funcional** |
| Transformaciones del diseño (rotar, desplazar, centrar, bloquear), en Preparar | **Funcional** |
| Operaciones: aislamiento, vaciado, perforación, contorneado con pestañas, exposición láser | **Funcional y probada** |
| Secuencia de fabricación ordenada y reordenable, con revisión del orden | **Funcional** |
| Pausas manuales y automáticas en los cambios de herramienta o de cara | **Funcional y probada** (ver `docs/ETAPA_E.md`) |
| G-code para GRBL 1.1: un archivo por tramo (sin M0), en carpeta o ZIP, con LEEME; lector/validador | **Funcional y probado** (sin probar aún en la máquina) |
| Ventana de cambio de herramienta (mover, cero Z con sonda o papel) y listas de seguridad emergentes | **Funcional** con la máquina simulada y con GRBL (emulador); sin probar aún en la máquina real |
| Simulación 2D/3D: placa realista con arranque de material (más resolución al acercarse), herramienta 3D translúcida minimalista tapada por la placa, cámara que sigue a la herramienta, cubo de orientación | **Funcional** (mapa de alturas ≈ 0,05 mm; de cerca, hasta 0,005 mm en la zona a la vista) |
| Calibración: mapa de alturas (continuidad o 3D), fiduciales finos (a ojo) y anchos (sonda 3D, 3 puntos), bordes de la placa | **Funcional y probada** con la máquina simulada (ver `docs/ETAPA_F.md`), dentro de Dispositivo; con GRBL, mismas rutinas (sin probar aún en la máquina real) |
| Pestaña Dispositivo (antes Control CNC) al estilo de Candle: visualizador en vivo (herramienta en la posición enviada), programa línea a línea, consola, calibración y correcciones | **Funcional** con la máquina simulada y con GRBL |
| Activar las correcciones del G-code (mapa de alturas, alineación) con avisos críticos | **Funcional** |
| Comunicación con la CNC (GRBL 1.1) por USB: conexión, estado en vivo, mover, ceros X0/Y0/XY0/Z0, sonda, calibración, envío por conteo de caracteres, pausa, parada segura, alarmas y errores en español, ajustes en marcha, lectura y edición de `$$`, movimiento continuo con teclas configurables (mantener = mover, soltar = parar), emulador de GRBL para ensayar (ver `docs/ETAPA_G.md`) | **Funcional y probada** con el emulador y un puerto serie virtual; **pendiente de probar en la máquina real**. Requiere Qt Serial Port |
| Rendimiento (v0.9.3): visor 2D por mosaicos en varios hilos, nítido mientras se desplaza o amplía; simulación a ~60 fps, repintando solo lo que cambia, con el detalle fino en segundo plano; dibujo optimizado también en Debug; pantallas bajas sin controles encimados (ver `docs/RENDIMIENTO.md`) | **Funcional** |
| Edición (v0.9.4): **Deshacer / Rehacer** (Ctrl+Z, Ctrl+Y) de todo el proyecto (capas, placa, colocación, secuencia, fiduciales, calibración), agrupando los cambios seguidos; la rueda del ratón solo cambia un campo después de hacer clic en él (si no, desplaza el panel); fiduciales definidos en la operación «Agujeros fiduciales» y visibles en el visor | **Funcional** |
| Dispositivo (v0.9.5): controles compactos (coordenadas, Mover y ceros en una fila con «Z-probe»), Home de la máquina ($H) en la casa central y «work» para ir al cero de trabajo, paso en lista, avance manual (1000 mm/min por defecto) y husillo con encendido confirmado, mapa de alturas con punto de referencia en el centro (o «aquí»), notificaciones en burbuja en lugar del panel de mensajes, ventanas emergentes que caben en la pantalla, cubo 3D proporcional, translúcido y arrastrable | **Funcional** |
| Modo láser (v0.9.11): Dispositivo cambia solo el modo láser de GRBL ($32=1 antes de los archivos de láser, $32=0 antes de los de fresa; confirma la primera vez), botón «Modo láser» y **puntero láser** (S del perfil, 45 por defecto) en Dispositivo y en la pausa del láser; con el modo láser la interfaz pasa de «Husillo / RPM» a «Láser / %»; la potencia máxima del láser es la S máxima del husillo ($30 compartido, opción del perfil) | **Funcional** (probado con la máquina simulada y el emulador de GRBL; falta probar con el láser real) |
| Simulación (v0.9.12): el cabezal de la línea de tiempo se repinta bien (ya no deja rastro y avanza también a ×1); la reproducción sigue sola de un archivo al siguiente, sin ventanas, hasta pulsar Pausa; la máscara antisoldante verde aparece justo antes del primer archivo de láser y, entre pistas (sin cobre), se ve más oscura | **Funcional** (probado en simulación; solo es visualización, no toca la máquina) |
| Recorridos más eficientes (v0.9.13): el vaciado termina cada zona de cobre entera antes de pasar a otra y, dentro de ella, recorre los anillos en árbol (cada rama se acaba antes de volver a la siguiente), entrando por el punto del contorno más cercano; el láser expone cada zona (contorno y relleno en zigzag local) antes de pasar a la más cercana, en vez de barrer toda la placa fila a fila (en la prueba, 10× menos desplazamientos en vacío); el orden de tramos usa distancias exactas y también entra por el punto más cercano en los lazos de varias profundidades (aislamiento) | **Funcional** (probado en simulación; falta comparar tiempos en la máquina real) |
| «Evitar pasadas innecesarias» (v0.9.14, aislamiento y vaciado; sección Desplazamientos): la operación no pasa por donde una operación de fresa anterior de la misma cara ya retiró el cobre, así se puede dar primero una pasada con una fresa gruesa y después otra con una fina que solo recorre lo que la gruesa no pudo despejar (en la prueba, 83 mm en lugar de 7858 mm). Los anillos o contornos se parten en tramos y se omiten los que caen dentro de lo ya despejado; si cambia, se mueve o se desactiva una operación anterior, la posterior se marca para recalcular | **Funcional** (probado en simulación; falta comprobar el resultado con las dos fresas en la máquina real) |
| Vaciado y enlaces (v0.9.15): con «Evitar pasadas innecesarias», el vaciado ya no recorta los anillos de toda la región (eso hacía saltar de una zona a otra): lo que falta por retirar se convierte en una geometría nueva, cada zona se amplía un poco hacia lo ya despejado y se vacía entera, como una zona normal, antes de pasar a la más cercana. El enlace sin subir puede rodear por lo ya retirado cuando el camino recto toca el cobre (búsqueda en una rejilla local, cada tramo comprobado con la geometría exacta). El coste de subir cuenta las aceleraciones, y se sigue abajo aunque tarde hasta un 25 % más, porque cada penetración castiga a las fresas finas. En el vaciado, las ramas sin bifurcaciones se recorren desde el extremo más cercano. En las pruebas, entre pads se pasa de 30 a 19 subidas y la fresa fina tras la gruesa de 28 a 8 (493 s → 284 s) | **Funcional** (probado en simulación; falta comprobarlo en la máquina real) |
| Modo Sender estándar, fase 1 (v0.10.0): interruptor «PCB / Sender estándar» en la barra superior, guardado con el proyecto. En modo estándar, un degradado verde ligero cubre la sexta parte superior de la ventana y aparece o se apaga de forma progresiva; Operaciones y «Generar» se recogen con una animación y Preparar muestra la máquina y el **material base** (madera, metal, plástico u otro; ancho, largo y altura; X0 Y0 en la esquina inferior izquierda y Z = 0 en la superficie) con su validación frente al recorrido de la máquina y las sondas que admite (madera y plástico: solo la 3D; metal: continuidad o 3D). El visor dibuja el material y la simulación usa su tamaño y su altura. Botones sin redondeo en todo el tema. Aún no: G-code externo validado, transformaciones, calibración y colores del material en la simulación (fases 2 a 5) | **Funcional** (probado en simulación y en la interfaz; falta usarlo con la máquina real) |
| Modo Sender estándar, fase 2 (v0.10.1): abrir programas G-code (Fusion y similares) desde Preparar → Programa G-code, el menú Importar o arrastrándolos; se guardan dentro del proyecto. Validación según GRBL 1.1: lo que GRBL rechazaría (G43, ciclos fijos, palabras no admitidas, F sin definir, arcos imposibles, variables) es un **error** y bloquea el envío; el M6 se convierte en una pausa M0 con el husillo parado (advertencia), y son **advertencias** que permiten enviar: cortar fuera del material (en rojo en el visor), atravesarlo, G0 moviéndose dentro del material, avanzar con el husillo parado, avance o S por encima de los máximos de la máquina y un programa más grande que su recorrido. El visor dibuja las trayectorias sobre el material; Simular reproduce el programa con arranque de material y Dispositivo lo carga para enviarlo. Varios programas se ejecutan en orden, con cambio de herramienta y cero Z entre ellos. Aún no: diámetro real de la herramienta y color del material en la simulación, transformaciones y calibración (fases 3 a 5) | **Funcional** (probado en simulación, con el emulador de GRBL en las pruebas y en la interfaz; falta enviarlo a la máquina real) |
| Modo Sender estándar, fase 3 (v0.10.2): colocación del programa sobre el material en Preparar → Programa G-code: desplazar X/Y, girar (cualquier ángulo, botones de ±90°), espejo izquierda ↔ derecha y arriba ↔ abajo, escala en X/Y (Z no cambia), «Centrar en el material», «A X0 Y0» y restablecer. Se gira, espeja y escala alrededor del centro de lo que corta el programa. El G-code se reescribe línea a línea (mismas líneas, comentarios conservados): destinos absolutos y vectores G91, arcos con I/J girados y R escalado, sentido G2 ↔ G3 invertido con el espejo, pulgadas convertidas; G53, G28/G30, G10 y G92 se dejan tal cual con aviso, y es un error girar arcos fuera del plano XY o una línea con solo X o Y sin conocer la otra. La validación, el visor, Simular y el envío usan el programa colocado; la colocación se guarda con el proyecto y se puede deshacer. Corregido: al abrir un proyecto no se recuperaban sus programas G-code | **Funcional** (probado en simulación y en la interfaz; falta enviarlo a la máquina real) |
| Modo Sender estándar, fase 4 (v0.10.3): calibración sobre el material en Dispositivo → Calibración. El material hace de placa (una cara, la superior; X0 Y0 en su esquina inferior izquierda; espesor = su altura), así que funcionan igual el mapa de alturas, los bordes con la sonda 3D (superior y derecho, o los cuatro, que centran el trabajo y miden el tamaño real) y las correcciones del G-code al enviarlo. Sondas según el material: con madera, plástico u otros, la de continuidad aparece desactivada y no se puede usar (no conducen); con metal, las dos. «Ajustar a lo que corta el programa» ajusta la zona del mapa al G-code ya colocado; sin pestaña de fiduciales ni taladros de PCB; textos y máquina simulada del material (la madera no cierra el circuito de continuidad) | **Funcional** (probado con la máquina simulada; falta medir madera y metal en la máquina real) |
| Modo Sender estándar, fase 5 (v0.10.4): simulación con el material base y la herramienta real. Colores del material (madera, metal, plástico u otro) en Simular y en la vista de Dispositivo, en la superficie, en el fondo de los cortes y en los cantos. Las herramientas se leen de la cabecera de Fusion («T1 D=6 … flat end mill», «TAPER=45deg» de las de chaflán → fresa en V de 90°, «drill» → broca) y de las palabras T: cada tramo arranca material con su diámetro, aunque haya varias herramientas en el mismo archivo. Sin descripción se supone una fresa plana de 3,175 mm (con aviso). Preparar muestra las herramientas del programa y Simular la del movimiento en curso | **Funcional** (probado en simulación) |
| Máquina simulada en el tiempo y bordes sin choque (v0.10.8): con la máquina simulada, las órdenes de la calibración, el Z-probe, los sondeos y las idas a un punto **se mueven en el tiempo** (G1, G38.x y $J= a su F; G0 a la velocidad máxima del perfil) dividido por el factor «Simulación: ×N» de Dispositivo; «?» y el visualizador dan las posiciones intermedias y «Detener» lo deja donde está (el envío de programas sigue con su propio ritmo; las pruebas, al instante). El visualizador dibuja el **rastro de la sonda** y sus puntos (pendientes en rojo, medidos en verde, fallidos en naranja); la calibración tiene un **registro en vivo** de cada paso con su orden y la respuesta; si una rutina falla, la vista se queda en el punto del fallo (marcado). **Corregido el error:choque de «Bordes de la placa»** («G90 G0 Z-9.223» con un material grande): los puntos que no vuelven a buscar el canto bajaban con G0 a la distancia del primero (1 mm) y, con la pieza girada 0,5°, en 270 mm el canto se acercaba 2,4 mm y la bola caía sobre el material. Ahora junto al canto se baja y se avanza siempre con **G38.3** a la velocidad de búsqueda; la **retirada del canto** (distancia de salida) debe ser al menos radio de la sonda + desviación esperada (separación de los puntos × tan del «giro máximo esperado», 1° por defecto) + 2 mm (automática por defecto; si se pone menos a mano, se avisa antes de empezar y se ofrece el mínimo); si aun así toca, se detiene sin choque con un mensaje con el borde, el número de punto, X/Y y la profundidad | **Funcional** (probado con la máquina simulada; falta probar los bordes en la máquina real) |
| Preparar sin zonas vacías al arrastrar (v0.10.7): la imagen en caché de las trayectorias del modo estándar cubre la vista y un **margen del 50 % por cada lado**, así lo que entra al arrastrar ya está dibujado; si un arrastre largo sale del margen, la franja nueva se dibuja **al instante** con poco detalle (error ≤ 3 px, líneas de 1 px) y la nítida llega de otro hilo; un dibujo en segundo plano que ya no sirve (otra escala o la vista fuera de su zona) **se cancela**; las trayectorias se parten en trozos de ≤ 6 mm para dibujar solo lo que toca cada franja; Ver → Acercar/Alejar y las teclas +/− usan el mismo camino rápido que la rueda. Con un programa de 123 000 tramos: franja en < 1 ms (antes de partirlas, 80–170 ms), vista + margen en otro hilo 22–50 ms, ningún fotograma de arrastre con zonas vacías. No hizo falta dibujar por mosaicos de 256 px | **Funcional** (medido con la aplicación sin ventana; falta comprobarlo en tu equipo con «hembra v3.nc») |
| Girar con arcos en XZ/YZ, sólido 3D en Simular, material simple en Dispositivo y Preparar más fluido (v0.10.6): los arcos G18/G19 (redondeos de canto, perfiles en una cara lateral) se simulan como arcos de verdad y, al girar, espejar o escalar la colocación, se escriben como tramos rectos G1 con la tolerancia de GRBL (≤ 0,002 mm) en lugar de dar error; los avisos siguen indicando la línea del archivo original. Simular dibuja la pieza como **sólido**: lo atravesado baja hasta el fondo y deja ver la mesa (sin el hueco negro), las paredes de los cortes salen enteras con un color según su altura y luz suavizada, las caras laterales siguen el perfil del borde (un corte que llega al canto se ve de lado) y el relieve se ve también con la cámara por debajo de la superficie. En Dispositivo el material es solo un **prisma translúcido** (sin textura, relieve ni detalle). En Preparar, al arrastrar o hacer zoom con la rueda o con +/−, se mueve la imagen ya dibujada (≈ 5 ms por fotograma frente a 45 ms con 126 000 tramos) y la nítida se dibuja en otro hilo; Simular reutiliza los programas ya interpretados (cambiar la colocación: 100 → 72 ms; abrir: 91 → 55 ms). El aviso al cargar un trabajo con errores ya no dice siempre «GRBL no ejecutaría» | **Funcional** (medido con la aplicación sin ventana; falta comprobarlo en tu equipo con «hembra v3.nc») |
| Rendimiento con G-code grande y relieve 3D real (v0.10.5): con un programa de 240 KB lleno de arcos (126 000 tramos), Preparar pasa de 850 ms a 6 ms por repintado (polilíneas con nivel de detalle según el zoom, sin suavizado cuando hay muchos puntos e imagen en caché) y Simular salta a la mitad en 0,14 s en vez de 1,2 s (en tramos seguidos de fresa plana a la misma Z no se vuelve a calcular el círculo ya cortado; da exactamente lo mismo). La vista 3D de Simular y de Dispositivo muestra el **relieve real** de la pieza: malla del mapa de alturas rasterizada en varios hilos, con las paredes y los fondos de los cortes a su altura, lo atravesado sin dibujar, la herramienta tapada por las paredes y visible dentro de los huecos, y la imagen reutilizada mientras no cambie nada (unos 17–19 ms por fotograma con arranque de material). Con material base la profundidad se ve en sus proporciones reales (×1; en PCB sigue ×10). La colocación del programa gira, espeja y escala por defecto alrededor de X0 Y0 del propio G-code (opción: centro de lo que corta) | **Funcional** (medido con la aplicación sin ventana; falta comprobar los fps en tu equipo) |
| Láser (v0.9.10): la exposición láser sirve para la corrosión (resina) o para la **máscara antisoldante** (retira la máscara sobre los pads: las aberturas de la capa de máscara del diseño, con expansión ajustable); operación **«Agujero de referencia del láser»** (agujero pasante fino) y, en la pausa antes del láser, ir al agujero y **fijar el origen X0 Y0** con el haz centrado en él; o bien alineación del láser marcando a mano puntos de los **bordes inferior e izquierdo** donde el haz sale de la placa (giro y desplazamiento propios de los archivos de láser) | **Funcional** (probado en simulación; falta probar con el láser real) |
| Envío y calibración (v0.9.9): en la pausa entre archivos la herramienta va sola al punto de referencia (botón para volver si se mueve), teclas de movimiento en esa ventana y en el volteo, y cerrar la ventana (Esc) ya no pierde lo hecho: «Reanudar» vuelve a ella; bordes opcionales en las cuatro caras (la placa se centra entre bordes opuestos y se mide su tamaño real); mapa de alturas sin selector de cara (la primera de la secuencia o la del archivo en curso), zona por centro y tamaño, ajuste al área de trabajo con desfase (con aviso) y «Ajustar a espacio PCB» (el contorneado), zona editable desde el volteo, historial de mapas con recuperación («Archivo recuperado»); operaciones: botón para volver al valor de la herramienta, altura de desplazamiento propia y enlace de tramos sin subir en aislamiento y vaciado | **Funcional** (probado en simulación; falta probar en la máquina real) |
| Corte del área de trabajo (v0.9.8): operación nueva que recorta del material bruto (una placa grande o irregular) el rectángulo definido en Proyecto, por fuera, con pestañas y **radio de esquinas** ajustable (electrodeposición); va antes que el resto, con aviso si no es la primera | **Funcional** (probado en simulación; falta probar en la máquina real) |
| Dispositivo y calibración (v0.9.7): la herramienta se desliza entre posiciones (sin saltos al llegar cada OK); parámetros de cada operación propios (avance, husillo, paso, profundidad, solapamiento), en naranja si difieren de la herramienta guardada; bordes: retirada del canto al tocarlo, sin volver a buscar el canto en los puntos siguientes y distancias ajustables; mapa de alturas con subida antes de la medición precisa ajustable | **Funcional** (pendiente de probar en la máquina real) |
| Notificaciones (v0.9.6) al estilo de Qt Creator: tarjetas compactas abajo a la derecha, título centrado, barra del color de la gravedad que se vacía hasta que desaparecen (los errores se quedan), clic para ver el detalle y botón con contador en la barra de estado para mostrarlas u ocultarlas | **Funcional** |
| Doble cara: volteo guiado en el envío, con soportes fijos (se conserva la alineación de la cara superior, por bordes o fiduciales, y se confirma la esquina marcada) o midiendo de nuevo (dibujo e instrucciones según el eje, fiduciales medidos desde abajo, detección de volteo sobre el eje equivocado y de fiduciales que no casan, cara inferior regenerada con la alineación), avisos de planificación y patrón de fiduciales asimétrico (ver `docs/ETAPA_H.md`) | **Funcional y probada** con la máquina simulada; pendiente de probar en la máquina real |

Desde la v0.8.0 la aplicación **se conecta con la CNC** (GRBL 1.1 por USB). Aún no se ha probado con la máquina
real: siga la lista «Primera conexión» de `docs/ETAPA_G.md` y, antes de la primera placa, ejecute el programa en
vacío con el cero Z por encima del material. También puede seguir exportando el G-code y enviarlo con su programa
habitual (p. ej. Candle).

## Compilar (Windows, Qt Creator + MinGW)

Requisitos: Qt 6.5 o superior con los módulos *Widgets* y *Concurrent*
(incluidos en qtbase), CMake ≥ 3.16 y un compilador C++17. Para conectar con la CNC
hace falta además **Qt Serial Port** (Qt Maintenance Tool → Qt 6.x → Additional
Libraries → Qt Serial Port); sin él, el programa compila y funciona con la máquina
simulada y el emulador de GRBL.

1. Abrir `CMakeLists.txt` en Qt Creator y elegir el kit *Desktop Qt 6.x MinGW 64-bit*.
2. Si existía una carpeta `build/` de la versión anterior: *Compilar → Borrar la caché de CMake y volver a configurar*.
3. Compilar y ejecutar `Adza_pcb_studio`.

Línea de comandos:

```
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<ruta de Qt>/6.x/mingw_64
cmake --build build
ctest --test-dir build --output-on-failure
```

**Para usar el programa, compile en *Release* o *Profile*** (selector de configuración de Qt Creator, abajo a la
izquierda). *Debug* sirve para depurar y es bastante más lento en la interfaz. Aun así, con
`ADZA_OPTIMIZE_CORE_IN_DEBUG` (ON por defecto), el núcleo (CAM, simulación, Gerber) se optimiza también en Debug.

Opciones de CMake: `ADZA_BUILD_APP` (ON), `ADZA_BUILD_TESTS` (ON) y `ADZA_OPTIMIZE_CORE_IN_DEBUG` (ON). Con
`-DADZA_BUILD_APP=OFF` se compilan el núcleo y sus pruebas sin Qt.

## Pruebas

* `adza_core_tests`: geometría, Gerber, Excellon, clasificador de capas, perfil de máquina, CAM, pausas, postprocesador, lector de G-code, simulación de material, máquina virtual, rutinas de calibración, corrector de G-code y protocolo, envío y emulador de GRBL (sin Qt).
* `adza_app_tests`: importación de archivos/ZIP, almacén de perfiles JSON, modelo de proyecto.
* `adza_link_tests`: enlace con GRBL sobre el emulador y, en Linux, sobre un puerto serie virtual.
* `adza_ui_tests`: diálogo de máquinas y ventana principal en modo sin pantalla (incluida la conexión con el emulador).

Si `ctest` no encuentra las DLL de Qt en Windows, añada `<Qt>/bin` al `PATH`.

## Estructura

```
src/core/        Núcleo C++17 sin Qt (unidades: mm, eje Y hacia arriba)
  geometry/      Tipos, booleanas y offsets (Clipper2), transformaciones 2D
  gerber/        Intérprete Gerber y macros de apertura
  excellon/      Intérprete Excellon
  layers/        Detección de la función de las capas
  machine/       Perfil de máquina y sondas
  tools/         Herramientas y ancho efectivo de corte
  board/         Placa, material bruto, colocación del diseño y volteo
  cam/           Operaciones de manufactura, pausas, trayectorias, validación y postprocesador GRBL
  gcode/         Lector/validador de G-code y planificador de movimientos (tiempos)
  sim/, calib/   Máquina virtual, simulación de material, calibración y corrector de G-code
  grbl/          Protocolo de GRBL 1.1, envío por conteo de caracteres y emulador
src/app/
  services/      Importación, ZIP, proyecto .adza, perfiles y herramientas (JSON), modelo, exportación de G-code,
                 enlace con la máquina (simulada, GRBL por USB o emulador) y envío de programas
  ui/            Ventana, visores 2D/3D, capas, placa, operaciones, exportación, simulación, máquinas, herramientas
tests/           Pruebas (doctest + CTest)
external/        Clipper2, miniz, doctest
docs/            Auditoría e informes de cada etapa
```

## Seguridad

Este software controlará una máquina con herramientas giratorias. Una parada
por software nunca sustituye al paro de emergencia físico. Use protección
ocular, extracción de polvo (fibra de vidrio y cobre) y sujeción firme de la
placa, y supervise siempre el mecanizado.
