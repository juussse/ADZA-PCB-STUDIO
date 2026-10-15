# Informe de la etapa F: calibración de la placa real

Fecha: 14-oct-2026 · Versión 0.6.0

## Requisitos del usuario

1. **Mapa de alturas** con la sonda de **continuidad** o con la **3D** sobre la superficie de cobre. Se **activa en la
   pestaña CNC**:
   * si no está activado, **advertencia crítica**;
   * si está activado pero aún no se ha medido, advertencia de que **el resultado puede ser inadecuado**.
2. **Agujeros fiduciales**, de dos tipos:
   * **finos**: se pone la herramienta encima y se alinea **a ojo**; luego se guarda la posición con
     «Asignar nueva coordenada». Es impreciso porque depende del operador;
   * **anchos** (más de 2 mm, típicamente 3–4 mm): la bola de la sonda 3D entra en el agujero, toca la pared en
     **3 puntos** y se calcula el centro.

   Se admiten de **3 a 4 agujeros**.
3. **Desviación por los bordes**:
   * se indican la esquina inferior izquierda aproximada, el ancho y el alto de la placa;
   * la sonda 3D sondea en Z avanzando en Y hasta que ya no detecta la placa (borde superior), baja a la altura del
     canto y lo toca con precisión, en varios puntos;
   * repite lo mismo con el borde derecho;
   * con las dos rectas calcula el giro y el centro.
4. Todos los métodos **ajustan el G-code final** para que coincida con la placa real. Se activan en la pestaña CNC, cada
   uno con sus advertencias.

## 1. Arquitectura

```
núcleo (sin Qt)
  sim/VirtualCnc          máquina virtual con GRBL simplificado y una placa «real»
  calib/Calibration       modelo de datos, ajustes (rígido, recta, círculo, bordes) y avisos
  calib/ProbeRoutines     rutinas de sondeo sobre una interfaz síncrona GrblIO
  calib/GcodeCorrector    aplica alineación y mapa de alturas al texto del G-code
  board/Fiducials         definición de los fiduciales y posiciones sugeridas
  cam (FiducialGenerator) operación «Agujeros fiduciales»
aplicación
  services/MachineLink    SimulatedMachineLink sobre VirtualCnc; LinkGrblIO (rutinas ↔ enlace)
  services/GcodeExport    applyCalibration(), calibrationNotices()
  ui/CalibrationPage      pestaña Calibración (vista de la máquina, mover ejes, los tres métodos)
  ui/CncPage              pestaña Control CNC: activar las correcciones, avisos, exportar
```

* Las rutinas generan las mismas órdenes de GRBL que se enviarán a la máquina real. En la Etapa G basta con un
  `GrblIO` sobre el puerto serie que espere cada respuesta.
* Todas las mediciones se guardan **por cara**, en coordenadas de trabajo, porque al voltear la placa todo cambia.
* Los datos van en el proyecto `.adza`, en la sección `calibration`.

## 2. Máquina simulada

Hasta la Etapa G no hay conexión con la CNC. La pestaña Calibración trabaja con una máquina **simulada** cuya placa
«real» no coincide a propósito con la nominal:

* desplazada 0,6 mm a la derecha y 0,45 mm hacia abajo respecto al cero de trabajo;
* girada 0,5°;
* inclinada (0,07 mm/100 mm en X y −0,04 en Y) y ondulada (±0,025 mm);
* con los fiduciales ya taladrados.

`sim::VirtualCnc` responde como GRBL a estas órdenes:

| Orden | Comportamiento |
|---|---|
| `G0`, `G1` | movimientos absolutos (G90) y relativos (G91) |
| `$J=` | movimiento manual |
| `G38.2` | sondeo con ALARM:5 si no toca, y ALARM:4 si ya estaba tocando al empezar |
| `G38.3` | sondeo sin alarma si no toca |
| `G10 L20 P1` | fija el cero de trabajo |
| `$X`, `?`, `$#` | desbloqueo, estado y origen G54 |

* **Choques:** un movimiento que tocaría la placa o la base se detiene y responde con un error.
* **Sonda de continuidad:** solo dispara al tocar el cobre. Sobre un agujero llega a la base sin disparar, y con
  `G38.2` eso da alarma.
* **Sonda 3D (bola):** dispara al tocar cualquier cosa (cobre, canto de FR-4, pared de un agujero, base), con la
  geometría exacta de la esfera.
* **Herramienta:** su longitud es variable. La sonda 3D es más larga que la fresa, lo indicado en el perfil más un
  error de 0,37 mm, así que el cero Z de la fresa no le sirve. Por eso las rutinas siempre miden antes la superficie.

## 3. Mapa de alturas

* **Zona:** por defecto, el material menos 6 mm por cada lado, fuera de los fiduciales sugeridos. El botón «Zona de las
  trayectorias» la ajusta a lo que se va a cortar.
* **Puntos:** de 2×2 a 40×40, unos 15 mm entre puntos por defecto. El recorrido es en zigzag.
* **Punto de referencia** (se mide el primero). Desde la v0.9.5, por defecto en el **centro de la placa**; «Referencia
  aquí» lo pone en la posición actual de la herramienta y «Referencia al centro» lo devuelve al centro. Se ve en el
  visualizador como una cruz roja «ref.»:
  * con la sonda de **continuidad**, la herramienta es la sonda y el cero Z se fija ahí mismo;
  * con la **3D**, las alturas son relativas a ese punto y la pestaña recuerda que hay que fijar ahí el cero Z de la
    herramienta (botón «Ir a la referencia»).
* **Seguridad:**
  * se busca hacia abajo solo hasta 1 mm bajo la referencia, y nunca a menos de 0,3 mm del fondo de la placa (así no se
    raya la base si hay un agujero);
  * cada punto se mide con aproximación rápida (`G38.3`) y luego lenta (`G38.2`);
  * la altura de desplazamiento sigue lo más alto medido hasta el momento.
* **Puntos sin contacto** (agujero, borde): se marcan, se rellenan con la media de sus vecinos y se avisa.
* **Corrección:** la Z de cada movimiento recibe la altura interpolada (bilineal) en ese punto, relativa a la
  referencia. Los tramos de corte se dividen en piezas de como mucho 1 mm (ajustable) para seguir la superficie. Fuera
  del mapa se usa la altura del borde, y se avisa.

## 4. Agujeros fiduciales

### Definición

> Desde la v0.9.4 los fiduciales se definen en **Operaciones**, en la sección «Fiduciales» de la
> operación «Agujeros fiduciales» (al añadirla se colocan 4 en las esquinas). Las posiciones se ven en el
> visor. Dispositivo → Calibración solo los mide y muestra un resumen, con un botón que abre la operación.

* **Tipo:** finos (0,8 mm por defecto) o anchos (3 mm por defecto; mínimo 2,2 mm para que entre la bola).
* **Cantidad:** 3 o 4.
* **Posición:** en coordenadas de diseño. «Sugerir posiciones» los coloca en las esquinas del material, dejando pared
  alrededor. Con 3, la disposición es asimétrica: si se voltea la placa al revés, el error del ajuste lo delata.
* **Operación «Agujeros fiduciales»** (nueva):
  * con broca del mismo diámetro, o con fresa más fina que fresa el círculo por niveles;
  * avisa si un agujero cae dentro de la placa terminada o sobre cobre;
  * conviene ponerla al principio de la secuencia: hay que taladrarlos antes de mover la placa.
* Al cambiar las posiciones o el tipo, la operación queda desactualizada y las mediciones anteriores se borran.

### Medición

* **Finos (a ojo):**
  * «Ir al fiducial» lleva la herramienta a la posición prevista y amplía la vista (12 mm);
  * se ajusta con los botones de mover hasta verla centrada sobre el agujero;
  * «Asignar nueva coordenada» guarda la posición actual.
* **Anchos (sonda 3D):**
  1. Mide la superficie junto al agujero (hacia el interior de la placa).
  2. Baja dentro del agujero con `G38.3`. Si toca la superficie, no está encima: **busca el agujero en anillos**
     alrededor de la posición prevista, hasta 2 mm.
  3. Toca la pared en 3 direcciones (90°, 210°, 330°) con aproximación rápida y lenta, y calcula la circunferencia.
  4. Repite desde el centro obtenido (segunda pasada).
  * La profundidad se elige para que la bola toque la pared sin rozar la base.
  * Al retroceder tras cada contacto no pasa nunca del punto de partida, para no tocar la pared contraria.
  * Avisa si el diámetro medido difiere del nominal más de 0,2 mm o si las dos pasadas no coinciden.
* **Predicción:** con 2 o más fiduciales medidos, el siguiente se busca donde lo sitúa el ajuste rígido. Con 1 se usa
  solo el desplazamiento.
* **Ajuste:** rígido (giro + desplazamiento) por mínimos cuadrados (Kabsch 2D). Muestra el error de cada fiducial, el
  medio y el máximo.

## 5. Bordes

* **Datos:** esquina inferior izquierda aproximada, ancho, alto, puntos por borde (2–6) y avance de la búsqueda (1 mm).
* **Pasos:**
  1. Mide la superficie cerca de la esquina superior derecha.
  2. Para cada punto del borde, empieza 3 mm dentro de él y sondea en Z avanzando hacia fuera hasta que ya no hay placa.
     La altura de bajada se toma siempre de la superficie medida en ese punto: así, al rozar la esquina del canto, no
     se acaba bajando hasta la base.
  3. Ya fuera, a la altura del canto, lo toca en horizontal (rápido y lento) y descuenta el radio de la bola.
  4. Ajusta una recta a cada borde (mínimos cuadrados totales).
  5. El giro es la media ponderada de los dos bordes; la esquina superior derecha, su intersección. El centro se deduce
     de la esquina, el giro y las medidas.
* **Avisos:** si los bordes no forman 90° (± 0,3°) o si un borde es irregular.
* **Limitación:** supone una placa rectangular de medidas exactas. Con cantos irregulares, mejor fiduciales.

## 6. Pestaña CNC: activar las correcciones

* «Aplicar el mapa de alturas» y una sola alineación: ninguna, fiduciales o bordes. Se guardan con el proyecto.
* Muestra el estado medido de cada cara y una lista de **avisos** actualizada.
* **Avisos:**

  | Situación | Nivel |
  |---|---|
  | Mapa de alturas **desactivado** | **Crítico** (ventana con «Continuar de todos modos» / «Cancelar», por defecto se cancela) |
  | Mapa activado sin medir: «el resultado puede ser inadecuado» | Aviso |
  | Puntos del mapa sin contacto; el mapa no cubre todo el trabajo; desnivel > 0,3 mm | Aviso |
  | Sin alineación | Aviso |
  | Alineación activada sin medir: «el resultado puede ser inadecuado» | Aviso |
  | Fiduciales finos medidos a ojo (precisión limitada por el operador) | Aviso |
  | Menos de 3 fiduciales medidos; error > 0,08 mm (anchos) o > 0,25 mm (finos) | Aviso |
  | Bordes: supone placa rectangular de medidas exactas; bordes no perpendiculares | Aviso |
  | Corrección grande (> 3° o > 10 mm) | Aviso |

* **Desactivar el mapa** muestra la advertencia crítica; «Cancelar» lo deja activado.
* **Exportar** (desde la pestaña CNC o desde Operaciones):
  * el diálogo aplica las correcciones activas y medidas de la cara de cada archivo;
  * cada archivo corregido lleva en la cabecera `(ADZA CORRECCIONES APLICADAS: …)`;
  * antes de guardar aparecen los avisos: cada crítico en su ventana y los demás juntos;
  * la casilla «Aplicar las correcciones de calibración» permite exportar el G-code nominal, pero con el aviso crítico.
* **Corrector:** solo admite lo que escribe el postprocesador (G0/G1 absolutos). Arcos, G91, G28, G38 o G92 dan error y
  ese archivo no se modifica.

## 7. Pruebas

| Suite | Casos | Resultado |
|---|---|---|
| `adza_core_tests` | 90 | ✅ |
| `adza_app_tests` | 12 | ✅ |
| `adza_ui_tests` | 8 | ✅ |

Pruebas nuevas en el núcleo (10 casos):

* ajuste rígido, recta, circunferencia y bordes con datos exactos;
* mapa interpolado y relleno de puntos sin contacto;
* máquina virtual: continuidad sobre cobre y sobre un agujero, choque al bajar de más, bola junto al canto (centro a
  r = 1 mm exacto);
* mapa de alturas con continuidad: cada punto coincide con la superficie real (±2 µm) y el cero Z queda en la
  referencia. Sin cero aproximado se detiene con un mensaje claro;
* fiduciales anchos: centros con un error menor de 5 µm, diámetro 3,000 mm, ajuste a 0,6° ± 0,005°. La búsqueda
  automática encuentra los agujeros cuando la predicción está a 0,6–1 mm. Fuera del agujero se detiene con un mensaje
  claro, y la sonda de continuidad se rechaza;
* regresión: predicción a 0,5 mm del centro, junto a la pared (retroceso limitado);
* bordes: giro 0,6° ± 0,01°, esquina y centro con un error menor de 10 µm. Con medidas muy equivocadas se detiene;
* corrector: troceado (5 tramos de 2 mm), Z siguiendo la pendiente, giro de 90° y rechazo de G2 y G91;
* avisos: crítico sin mapa; sin medir, «puede ser inadecuado»; mapa que no cubre; «a ojo»;
* operación de fiduciales: fresado circular, taladro con broca exacta y error con menos de 3.

Prueba de interfaz nueva («Etapa F»), todo en la máquina simulada:

1. Fiduciales sugeridos y su operación al principio de la secuencia.
2. Mapa de alturas con continuidad (5×4 puntos).
3. Tres fiduciales anchos con la sonda 3D: giro 0,5° y desplazamiento (0,6; −0,45) recuperados.
4. Bordes: 0,5°.
5. Un fiducial fino a ojo.
6. Pestaña CNC y exportación:
   * archivos con la cabecera de correcciones;
   * sin correcciones, aviso crítico y cancelación por defecto;
   * desactivar el mapa pide confirmación.
7. El proyecto guarda y recupera la calibración.

## 8. Limitaciones y siguiente

* **Todavía no se ha probado en la máquina real:** todo está ensayado en la simulación. La conexión llega en la
  **Etapa G**:
  * `GrblIO` sobre el puerto serie;
  * la ventana de cambio de herramienta fijará Z en el **punto de referencia** del mapa.
* **Después de usar la sonda 3D** hay que montar la herramienta y volver a fijar el cero Z (la pestaña lo recuerda).
  Si se fija en otro punto distinto de la referencia, la corrección queda desplazada por la diferencia de altura entre
  los dos puntos.
* **La simulación de corte** muestra el G-code nominal (sin correcciones).
* **Doble cara (Etapa H):** los fiduciales son pasantes y ya se miden por cara (sus posiciones nominales en la cara
  inferior salen del eje de volteo). La Etapa H añadirá el flujo guiado de volteo.

## 9. Actualización F.1 (v0.6.1): pestaña Control CNC al estilo de Candle

### Peticiones

1. Pasar la calibración a la pestaña Control CNC: las dos usan la misma vista de la posición de la máquina.
2. Que esa vista dibuje la herramienta en la posición que le manda el G-code, como en la simulación.
3. Un emisor (sender) de G-code con consola, basado en la vista de Candle.

### Distribución

* **Izquierda: visualizador.** Es el mismo de la Simulación, en modo **«en vivo»**:
  * muestra el programa cargado (lo ya enviado, resaltado);
  * dibuja la herramienta (minimalista y translúcida en 3D) en la posición que le ha mandado el envío, o donde la dejan
    los movimientos manuales;
  * vistas en planta y 3D, seguir la herramienta, cubo de orientación y «Ampliar en la herramienta» (planta de 12 mm,
    para la alineación a ojo).
* **Capa de calibración** sobre el visualizador:
  * la **malla de interpolación** del mapa de alturas (cada celda medida dividida en 4 × 4, coloreada por altura, con
    sus líneas), los puntos medidos con su valor y el punto de referencia;
  * los fiduciales: nominal, medido y predicción;
  * los puntos de los bordes y la placa estimada;
  * en la simulación, el contorno y los agujeros de la placa «real».
* **Debajo, el programa línea a línea:**
  * columnas: línea, orden, estado (en cola, enviada, hecha, error) y respuesta de GRBL;
  * botones **Cargar el trabajo del proyecto** (genera el G-code con las correcciones activas), **Abrir G-code…**,
    **Enviar**, **Pausa / Reanudar** y **Detener**;
  * lista de archivos del trabajo y progreso (archivo, orden, tiempo).
* **Derecha:**
  * **Estado:** coordenadas de trabajo, de máquina y origen G54.
  * **Control:** mover los ejes; Fijar X0 Y0, Cero Z con continuidad, Ir a X0 Y0, Desbloquear, Montar la sonda y Montar
    la herramienta.
  * Pestañas:
    * **Consola:** órdenes manuales y respuestas; también muestra lo que envían la calibración y el programa (esto
      último, opcional).
    * **Calibración:** lo de la antigua pestaña.
    * **Correcciones:** activar el mapa de alturas y la alineación, con sus avisos, y exportar.
* **Pestañas de la ventana:** desaparece la pestaña Calibración (quedan Proyecto, Previsualización, Operaciones,
  Simulación y Control CNC).

### Envío

* **Un solo enlace con la máquina** para todo: calibración, consola, envío y cambio de herramienta. En la Etapa G se
  sustituirá la máquina simulada por GRBL en ese único sitio.
* **Antes de enviar:**
  * los avisos de calibración (el mapa de alturas desactivado es crítico y, por defecto, cancela);
  * la lista de seguridad.
* **Por líneas:** el envío va sin comentarios (GRBL tiene un búfer de 128 caracteres). Una respuesta de error o una
  alarma lo detiene y lo indica.
* **Entre archivos:** la ventana de **cambio de herramienta** (mover, cero Z con sonda o papel) y luego el siguiente
  archivo, con su lista de seguridad.
* **Con la máquina simulada:**
  * las órdenes salen al ritmo del planificador (×1 a ×1000) y la herramienta se ve donde está en ese instante;
  * con el husillo encendido, la máquina virtual deja cortar el material.
* **Con GRBL real (Etapa G):**
  * el ritmo lo darán las respuestas «ok» (protocolo de conteo de caracteres) y la posición, los informes de estado `?`;
  * Pausa enviará `!`, Reanudar `~` y Detener el reinicio por software (Ctrl-X).

### Pruebas

* La prueba «Etapa F» hace ahora todo dentro de la pestaña Control CNC:
  * carga el trabajo corregido (2 archivos);
  * lo envía a la máquina simulada con el cambio de herramienta entre archivos, midiendo Z en el punto de referencia;
  * comprueba que todas las líneas quedan «hechas» y que el visualizador deja la herramienta en el final del programa;
  * la consola responde a `$#`;
  * pausa, reanudación y detención a mitad de archivo.
* Resultado: núcleo 90 casos, servicios 12, interfaz 8, todos ✅ (versiones optimizada y de depuración).

## 10. Actualización F.2 (v0.6.2): vista del mapa, ajuste a la placa y taladros

### Vista del mapa de alturas

* **«Vista del mapa»** (en Calibración → Mapa de alturas):
  * **Colores:** la malla interpolada coloreada por altura.
  * **Relieve:** malla de alambre de la superficie interpolada con las alturas **exageradas**, para ver crestas y
    valles. Las líneas son más claras en las crestas. En 3D cada punto medido tiene una varilla hasta el cobre; en
    planta se ve en perspectiva oblicua.
  * **Solo los puntos.**
* **Exageración:** automática (el desnivel medido se ve de unos 3 mm, entre ×20 y ×3000) o la que se indique.
* **Puntos medidos:** finos y de un solo color (rojo). Los que no tocaron el cobre se ven huecos; el punto de
  referencia, con un anillo. El valor de cada punto solo aparece al acercarse.
* **Rejilla prevista** antes de medir: puntos grises pequeños.

### Ajustar a la placa

* **«Ajustar a la placa»** pone la zona del mapa sobre la **placa completa**, 1 mm dentro del borde, para que el mapa
  abarque todo el G-code.
* Si la placa ya está alineada (fiduciales o bordes), usa su **posición real** y recorta lo que sobresale por el giro.
* Mantiene la separación entre puntos.

### Puntos sobre taladros

* Antes de medir se comprueba si algún punto cae sobre un **taladro** (Excellon, incluidas las ranuras) o un
  **fiducial**:
  * en la posición real si la placa está alineada;
  * margen: 0,3 mm con la sonda de continuidad, o el radio de la bola + 0,2 mm con la 3D.
* Esos puntos se marcan con **✕ naranja** en la vista mientras se ajusta la rejilla.
* Al pulsar «Medir» con puntos sobre agujeros aparece un aviso con tres opciones:
  * **Reajustar los puntos:** busca la rejilla más parecida sin conflictos, con hasta 6 puntos más por eje y/o los
    bordes movidos hasta 3 mm (más ancha o más estrecha), sin salir de la placa.
  * **Ignorar:** por ejemplo, si los taladros aún no están hechos.
  * **Cancelar.**
* Es útil en doble cara: se taladra, se metalizan los agujeros, se vuelve a montar la placa y se repite el mapa.

### Pruebas

* **Núcleo:** detección de los puntos sobre agujeros y reajuste (sin conflictos, dentro del límite, sin cambios si no
  hay agujeros).
* **Interfaz:**
  * «Ajustar a la placa» da la zona de 1 mm a W−1 / H−1;
  * una rejilla con tres puntos sobre los fiduciales avisa, se reajusta sola y se mide;
  * las tres vistas se dibujan en planta y en 3D.
* Resultado: núcleo 91 casos, servicios 12, interfaz 8, todos ✅.

## 11. Actualización F.3 (v0.6.3): sujeción con ejes fijos

### Contexto del usuario

La placa se fija con unos soportes propios:

* cada uno tiene un eje circular corto que entra en uno de los 4 agujeros de las esquinas, donde se atornilla la placa;
* los soportes se atornillan aparte a la cama;
* al aflojar solo los tornillos de los ejes se saca la placa, y los ejes no se mueven, así que la placa (también
  volteada) vuelve exactamente a la misma posición.

### Bordes: lejos de las esquinas

* Nuevo ajuste **«Lejos de las esquinas»** (15 mm por defecto): ningún punto del borde superior ni del derecho se
  sondea a menos de esa distancia de una esquina. Los puntos se reparten por el centro de cada borde.
* La superficie de referencia se mide en el **centro** de la placa (antes, cerca de la esquina superior derecha, justo
  donde están los tornillos).
* Si la placa es demasiado pequeña para respetar esa distancia, la rutina se detiene con un mensaje claro.

### La misma alineación en las dos caras

* Nueva opción en Correcciones, **«La misma alineación en las dos caras (sujeción con ejes fijos)»**, activada por
  defecto y guardada en el proyecto.
* Una cara sin alineación medida usa el **giro y el desplazamiento medidos en la otra**, con el método elegido
  (fiduciales o bordes):
  * al exportar o cargar el trabajo, su G-code se corrige con esa transformación;
  * la cabecera dice «(medida en la otra cara)»;
  * la lista de avisos lo indica como información, en lugar de «sin medir».
* Si la cara tiene su propia medición, se usa la suya.
* El **mapa de alturas** nunca se comparte: cada cara tiene su superficie.
* **Por qué funciona:** la placa volteada ocupa el mismo rectángulo físico, con el mismo giro y desplazamiento, y el
  G-code de cada cara tiene su origen en la esquina inferior izquierda de la placa vista desde esa cara. Por eso la
  misma transformación (real = giro · nominal + desplazamiento) sirve para las dos.
* **Requisito:** los 4 agujeros de sujeción deben ser simétricos respecto al eje de volteo. Si la sujeción cambia,
  desactive la opción o mida también la otra cara.

### Pruebas

* **Núcleo:**
  * bordes: todos los puntos a 15 mm o más de las esquinas;
  * con 40 mm de distancia en una placa de 100 × 70, la rutina se detiene;
  * la cara superior sin medir usa la alineación de la inferior (sin su mapa) y con el aviso informativo;
  * sin compartir, vuelve el aviso «sin medir».
* **Interfaz:** la casilla está activada por defecto, cambia la alineación de la otra cara y se guarda en el proyecto.
* Resultado: núcleo 91, servicios 12, interfaz 8, todos ✅.
