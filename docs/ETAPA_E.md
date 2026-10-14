# Informe de la etapa E: pausas, G-code para GRBL 1.1 y simulación

Fecha: 13-oct-2026 · Versión 0.5.0

> **Actualización E.1 (13-oct-2026, v0.5.1):** por petición del usuario, las pausas **ya no se escriben en el G-code**
> (no hay `M0`). El trabajo se divide siempre en **archivos separados** en cada pausa y en cada cambio de herramienta o
> de cara, y la aplicación pregunta en una **ventana emergente** cuándo continuar. Ver la sección 10; donde el resto del
> informe habla de `M0` o de «un solo archivo», prevalece la sección 10.

## Requisitos del usuario

1. Antes de la etapa: las transformaciones del diseño (rotar, desplazar) pasan a la pestaña **Previsualización**, para ver al momento lo que se le hace al Gerber.
2. Una operación de **pausa** (interrupción) que se vea directamente en la secuencia, en el sitio donde se detendrá el programa.
3. Pausas **manuales** y una opción que las añada **automáticamente** cuando dos operaciones usan herramientas distintas.
4. A futuro: después de cada pausa, poder **volver a calibrar la altura** por el cambio de herramienta.
5. Etapa E propiamente dicha: postprocesador GRBL, lector/validador de G-code y simulación.

## 1. Transformaciones en Previsualización

* El panel «Transformaciones del diseño» está ahora bajo la lista de capas, junto al visor 2D/3D. La pestaña Proyecto indica dónde encontrarlo.
* Se añadieron botones de **desplazamiento por pasos** (← → ↑ ↓) con un paso configurable (1 mm por defecto).
* Sigue sin ser una operación de fabricación. El bloqueo («placa ya empezada») funciona igual.

## 2. Pausas

### Modelo

* `OperationType::Pause` es un elemento más de la secuencia: se puede mover, desactivar, duplicar o eliminar como cualquier operación. No genera trayectorias.
* Campos: mensaje para el operador, motivo (manual, cambio de herramienta, cambio de cara), `automatic` y `recalibrateZ`.

### Pausas automáticas (`cam::syncAutomaticPauses`)

* La opción **«Pausas automáticas en los cambios de herramienta y de cara»** está activada por defecto y se guarda con el proyecto.
* Pone una pausa delante de cada operación activa cuya herramienta (o cara) difiere de la de la operación activa anterior. El mensaje dice qué herramienta retirar y cuál montar, o que hay que voltear la placa.
* Se recalcula al añadir, quitar, mover, activar o editar operaciones, y al generar la perforación (las brocas solo se conocen al generarla; hasta entonces se consideran distintas, que es el lado seguro).
* Si ya hay una **pausa manual** activa entre las dos operaciones, no se añade otra.
* Las automáticas que dejan de hacer falta (p. ej. al reordenar) desaparecen. Las que siguen conservan su identificador, si están activadas y la opción de recalibrar Z.
* Editar el texto de una automática, o desmarcar «Automática», la convierte en manual.
* Al desactivar la opción, las pausas existentes se conservan como manuales.

### Pausas dentro de una operación

Una perforación con varias brocas necesita cambiar de herramienta en mitad de la operación. En la secuencia, esas operaciones muestran cada herramienta como subelemento y, entre ellas, la fila «⏸ Cambio a …», que indica la pausa que se añadirá al exportar.

### Regla de seguridad del exportador

**Nunca se cambia de herramienta ni de cara sin parar el programa**: si falta una pausa (opción desactivada, pausa desactivada o cambio dentro de una operación), el postprocesador añade una **pausa obligatoria** y lo avisa.

### Recalibrar Z después de la pausa (preparado para la Etapa G)

* Las pausas de cambio de herramienta llevan «Volver a fijar el cero Z después de la pausa» marcado por defecto.
* En el G-code se escribe el marcador `(ADZA:RECALIBRAR_Z)`, junto a `(ADZA:PAUSA paso=N motivo=...)`.
* Según la documentación de GRBL 1.1 (no verificado todavía en su máquina), los movimientos manuales (`$J=`) solo se aceptan con la máquina en reposo (*Idle*), y un `G38.2` escrito después del `M0` no se ejecuta hasta reanudar. Es decir, no se puede mover ni medir durante la pausa. Por eso la recalibración no puede ir dentro del propio archivo. La hará el emisor de la Etapa G: detectará el marcador, dejará de enviar, guiará la medición con la sonda y continuará.
* Mientras tanto, con otros programas de envío hay dos opciones seguras, y el exportador lo explica:
  * exportar **un archivo por tramo** entre pausas y fijar el cero Z antes de cada uno;
  * usar fresas con **anillo de tope** (misma longitud), de modo que el cero no cambia.

## 3. Postprocesador GRBL 1.1 (`cam/GrblPost`)

| Aspecto | Implementación |
|---|---|
| Orden | El de la secuencia, de arriba abajo. Las operaciones desactivadas no se exportan. |
| Coordenadas | Colocado → trabajo con `machiningTransform`: espejo de la cara inferior según el eje de volteo, y X0 Y0 en la esquina inferior izquierda del material. Z0 = superficie del cobre. Láser: Z0 = foco. |
| Preámbulo | `G21 G17 G90 G94`, `G54`, `M5`. El primer movimiento es siempre en Z (subir a la altura segura). |
| Fresado | Retracción a la altura segura entre cadenas y bajada rápida solo hasta 0,5 mm sobre la superficie. Penetración al avance Z; corte al avance XY. Las pestañas suben dentro de la cadena. |
| Husillo | `M3 S…` y `G4 P…` (espera de arranque configurable) antes de cortar. Se vuelve a arrancar tras cada pausa. |
| Taladros | Movimientos explícitos (GRBL no admite `G81`–`G83`). Picoteo si el paso de la broca es menor que el 80 % de la profundidad. |
| Láser | `M4` (potencia dinámica, requiere `$32=1`), `S0` en todos los rápidos y la potencia en los avances. Así el láser no queda encendido en los rápidos aunque `$32` estuviera a 0. La potencia en % se convierte a S con el «S máximo del láser» de la máquina. |
| Pausas | `M5`, subida a la **altura de cambio de herramienta** y `M0`, con el mensaje en comentarios. |
| Final | `M5`, altura de cambio, `X0 Y0`, `M2`. |
| Comentarios | ASCII (sin tildes ni paréntesis anidados): programa, máquina, placa, origen, cara y volteo, herramientas en orden, tiempo estimado y, en cada paso, operación, cara, herramienta y parámetros. Todas las líneas tienen menos de 80 caracteres. |
| Archivos | Uno solo con `M0`, o uno por tramo entre pausas (`programa_01_aislamiento.nc`…), cada uno con su preámbulo, su final y «ANTES DE EMPEZAR: …». |
| Validación | Errores si hay operaciones sin generar, desactualizadas o con errores, si el material no está definido, o si hay movimientos fuera del material o con una profundidad excesiva. El texto generado se vuelve a leer con el validador: cualquier error es un fallo interno. |

Nuevos parámetros del perfil de máquina:

| Parámetro | Valor por defecto | Ajuste de GRBL |
|---|---|---|
| Altura de cambio de herramienta | 20 mm | — |
| Espera de arranque del husillo | 3 s | — |
| S máximo del láser | 1000 | `$30` con el láser |
| Aceleración XY | 200 mm/s² | `$120`/`$121` |
| Aceleración Z | 100 mm/s² | `$122` |
| Desviación de unión | 0,01 mm | `$11` |

Las aceleraciones son **supuestos conservadores**: hay que copiarlas del `$$` de la máquina; la Etapa G las leerá directamente.

## 4. Lector y validador de G-code (`gcode/GcodeProgram`)

* Interpreta `G0`/`G1`/`G2`/`G3` (I/J o R, círculo completo), `G4`, `G17`–`G19`, `G20`/`G21`, `G90`/`G91`, `G92`, `G38.x`, `M0`/`M1`/`M2`/`M30`, `M3`/`M4`/`M5`, F, S y comentarios `( )` y `;`.
* Detecta lo que GRBL 1.1 rechaza, citando el código de error:
  * ciclos fijos (`G81`–`G89`);
  * `M6`;
  * palabras no admitidas o repetidas;
  * avance sin F;
  * arcos imposibles o con radios incoherentes.
* Avisa de `G53`/`G28`/`G30`/`G10` (no se simulan) y de las líneas de más de 80 caracteres.
* **Planificador** como el de GRBL:
  * límites por eje;
  * aceleración trapezoidal;
  * velocidad en las esquinas según la desviación de unión;
  * búfer de anticipación finito;
  * paradas en `M0`, `G4` y en los cambios del husillo.
* Los tiempos se comprobaron con casos de resultado exacto: un trapecio de 100 mm a 600 mm/min con 10 mm/s² tarda 11 s, y dos tramos alineados tardan lo mismo que uno.

**Estimación:** es un modelo del planificador, no una medición. Con los valores reales de `$110`–`$122` debería acercarse a pocos por ciento del tiempo real, pero no se ha comparado todavía con la máquina. Los tiempos de la pestaña Operaciones siguen siendo la estimación simple de la Etapa D (sin aceleraciones); el tiempo realista es el de Exportar y Simulación.

## 5. Simulación (pestaña Simulación)

* «Simular» en Operaciones, o «Generar desde la secuencia», genera el G-code en memoria y lo carga. También se puede **abrir cualquier archivo de G-code**, que se valida.
* **Planta** (coordenadas de trabajo) o **3D** en perspectiva con el material y su espesor. En 3D, la profundidad se exagera (×10 por defecto) y la altura sobre la placa se dibuja a escala real.
* Los colores indican la profundidad (cian → magenta); el láser encendido es verde; los rápidos van en discontinua. Lo ya recorrido se resalta y la herramienta se ve en su posición.
* **Las pausas se marcan en el dibujo** en el punto donde se detiene la herramienta, y aparecen en una lista con su instante y su línea (clic para ir).
* Reproducción a ×1–×1000, barra de tiempo y «Siguiente pausa». **La reproducción se detiene en cada `M0`**, como la máquina, y muestra el mensaje.
* Se resalta la línea de G-code en ejecución.
* **Advertencia:** es una simulación geométrica: no demuestra que el material se haya retirado de verdad. Todavía no hay simulación de arranque de material (vóxeles / mapa de alturas).

## 6. Exportar G-code (diálogo)

El diálogo incluye:

* nombre del programa;
* un archivo o uno por tramo;
* comprobación previa con errores y avisos;
* lista de archivos con sus pasos, pausas, líneas y tiempo;
* vista del texto de cada archivo;
* botones **Simular** y **Guardar…**.

## 7. Pruebas

| Suite | Casos | Aserciones | Resultado |
|---|---|---|---|
| `adza_core_tests` | 78 | 2 000 | ✅ |
| `adza_app_tests` | 12 | 190 | ✅ |
| `adza_ui_tests` | 6 | 124 | ✅ |

Pruebas nuevas destacadas:

* **Pausas automáticas:**
  * sin pausa con la misma herramienta;
  * una con herramientas distintas, que es estable al resincronizar;
  * una manual sustituye a la automática;
  * desaparece al reordenar;
  * se quitan al principio y al final;
  * las operaciones desactivadas no cuentan;
  * pausa de volteo al cambiar de cara;
  * la perforación sin generar se trata como desconocida;
  * una automática desactivada se conserva.
* **Postprocesador:**
  * coordenadas de trabajo exactas en la cara superior y espejadas con los dos ejes de volteo en la inferior;
  * antes de cada `M0`, el husillo está parado y la herramienta a la altura de cambio;
  * tras cada pausa, el husillo vuelve a arrancar con espera antes de cortar;
  * **ningún rápido en XY por debajo de la altura segura**;
  * **nunca se corta con el husillo parado**;
  * láser apagado en todos los rápidos;
  * picoteo;
  * pausas obligatorias;
  * archivos por tramo;
  * errores que impiden exportar.
* **Lector:** arcos `G2`/`G3` con I/J, R y círculo completo; órdenes que GRBL rechaza; pulgadas e incremental; pausas con su texto; esperas y posición en el tiempo.
* **Interfaz:**
  * el panel de transformaciones está en Previsualización;
  * pausas automáticas visibles en la secuencia;
  * pausa manual tras la seleccionada;
  * edición del mensaje;
  * subelementos con la pausa interna de la perforación;
  * diálogo de exportación con uno y con cuatro archivos, guardados en disco;
  * la simulación se detiene exactamente en las 3 pausas y llega al final.
* **Placa real** (Ruthie, 100 × 80 mm: aislamiento, perforación con 5 herramientas y contorneado):
  * 22 461 líneas;
  * 6 pausas: 2 automáticas y 4 internas de la perforación;
  * tiempo estimado 1 h 00 min;
  * líneas de 72 caracteres como máximo;
  * cero errores al volver a leerlo.

## 8. Limitaciones

* **No se ha probado todavía en la máquina.**
  * Primera ejecución recomendada: «en vacío», con el cero Z unos centímetros por encima de la placa.
  * Después, una placa de pruebas.
* La recalibración de Z en las pausas depende del emisor de la Etapa G. Hasta entonces, use archivos por tramo o fresas con anillo de tope.
* Los arcos se exportan como tramos rectos (5 µm de tolerancia): los archivos son grandes, pero GRBL de 32 bits los procesa bien.
* El cálculo del G-code se hace en el hilo de la interfaz. Con los programas probados tarda menos de 1 s; con vaciados enormes podría notarse.
* La simulación es solo de trayectorias; la de arranque de material queda para más adelante.
* La altura de cambio de herramienta es relativa al cero de trabajo: si el cero Z está muy alto, puede superar el recorrido de la máquina (GRBL daría una alarma de límites por software si los tiene activados).

## 9. Siguiente

* **Etapa F (calibración):**
  * cero Z y mapa de alturas con la sonda de continuidad o la 3D;
  * registro de la placa con fiduciales/bordes (alinea el G-code con la placa real y con las operaciones anteriores);
  * aplicación de ese registro al exportar.
* **Etapa G:**
  * conexión con GRBL;
  * lectura y edición de `$$`;
  * envío supervisado;
  * asistente de pausa con recalibración de Z.

## 10. Actualización E.1: archivos separados y ventanas emergentes

### Petición

1. La pausa por cambio de herramienta no debe estar en el G-code: el programa separa el trabajo en archivos y pregunta cuándo continuar con el siguiente.
2. En esa misma ventana: botones para mover los ejes y volver a fijar la altura (con la sonda de continuidad o manualmente con papel), y luego pasar al siguiente archivo.
3. Al exportar: archivos separados en una carpeta o en un ZIP (también separados).
4. Los mensajes de seguridad (verificar la zona de trabajo antes de enviar, cambio de herramienta, etc.) en ventanas emergentes.

Decisión del usuario: la conexión real con la CNC sigue en la Etapa G. Mientras tanto, la ventana funciona completa con una **máquina simulada** (ensayo) y, sin conexión, solo guía los pasos.

### Postprocesador

* Sin `M0`. Se crea un archivo nuevo en cada pausa de la secuencia y en **cada** cambio de herramienta o de cara, aunque falte la pausa (regla de seguridad: nunca se cambia de herramienta con un programa en marcha).
* Cada archivo lleva su preámbulo, su final (husillo parado, altura de cambio, X0 Y0, `M2`) y en la cabecera qué hacer antes de ejecutarlo.
* `GcodeFile` indica la posición en el trabajo, la herramienta a montar, el motivo de la parada y si hay que volver a fijar Z.

### Exportar

* **Carpeta**: los archivos `programa_01_….nc`, `programa_02_….nc`… y `programa_LEEME.txt` con el orden y lo que hay que hacer entre archivos.
* **ZIP**: los mismos archivos separados y el LEEME dentro de un único `.zip`.

### Ventana de cambio de herramienta (`ToolChangeDialog`)

* Qué hacer (retirar/montar herramienta, voltear la placa, mensaje de la pausa manual) y cuál es el siguiente archivo.
* **1. Mover la máquina**: X±, Y±, Z± con paso (0,01–10 mm) y avance, y «Subir a la altura de cambio».
* **2. Volver a fijar el cero Z**:
  * **Sonda de continuidad**: doble aproximación con `G38.2` (búsqueda y segunda pasada lenta, con el recorrido, avances y espesor de placa de contacto del perfil) y `G10 L20 P1 Z…`; después sube.
  * **Papel**: bajar con pasos pequeños hasta que el papel roce y «Fijar Z aquí» (Z = espesor del papel).
* Si hay que fijar Z y no se hizo, al pulsar «Continuar» pide confirmación en una ventana emergente.
* **Sin conexión** (hoy, con la máquina real): los botones de máquina quedan inactivos y la ventana indica que el cambio y el cero se hacen con el programa de envío.
* **Máquina simulada** (ensayo): los botones funcionan; la simulación modela una herramienta de otra longitud, de modo que el cero Z deja de valer hasta medirlo.

### Ensayar el trabajo completo (pestaña Simulación)

«Ensayar el trabajo completo» recorre todos los archivos en orden:

1. antes de cada archivo, la **lista de seguridad** en una ventana emergente (zona despejada, placa sujeta, herramienta montada, ceros, protección ocular, paro de emergencia; con láser, `$32=1`); el botón «Enviar» solo se activa con todo marcado;
2. reproducción del archivo;
3. entre archivos, la **ventana de cambio de herramienta** con la máquina simulada.

### Ventanas emergentes de seguridad

Lista de seguridad antes de enviar, cambio de herramienta, falta de cero Z, láser, errores al generar y fin del trabajo se muestran en ventanas modales (`SafetyDialogs`).

### Pruebas

| Suite | Casos | Aserciones | Resultado |
|---|---|---|---|
| `adza_core_tests` | 78 | 2 007 | ✅ |
| `adza_app_tests` | 12 | 214 | ✅ |
| `adza_ui_tests` | 6 | 144 | ✅ |

Destacan:

* ningún archivo contiene `M0`;
* exportación a carpeta y a ZIP;
* ensayo completo con 4 listas de seguridad y los cambios de herramienta;
* medición con la sonda y método del papel en la máquina simulada;
* aviso al continuar sin fijar Z.

En la placa Ruthie salen 7 archivos (aislamiento, 5 de perforación y contorno) y el LEEME, sin `M0`.

## 11. Actualización E.2 (v0.5.2): simulación realista y corrección de un cierre inesperado

### Cierre inesperado (corregido)

* **Causa:** al marcar o desmarcar la casilla de una operación en la secuencia, las pausas automáticas se recalculaban y el árbol se reconstruía mientras Qt aún procesaba el clic sobre esa casilla. El elemento se destruía en mitad del evento (SIGSEGV en `QTreeWidget`, visto en Windows). Lo mismo podía pasar al soltar una operación arrastrada.
* **Solución:** el cambio se aplica justo después de terminar el evento. El árbol de la secuencia ya no permite editar texto.
* **Prueba de regresión:** clic real con el ratón sobre la casilla, desactivando y volviendo a activar una operación.
* **Otros dos fallos encontrados al probar:**
  * Si un cálculo terminaba antes de que llegara su aviso de fin, se lanzaba el siguiente y el resultado se perdía: la operación se quedaba «Generando…» para siempre. Ahora se controla con un indicador propio.
  * Al salir del campo «Nombre» sin cambiar nada, la operación se marcaba como desactualizada. Ahora solo se marca si algo cambió.

### Simulación

* **Herramienta con su forma:**
  * fresa en V: cono, punta y anillo de tope rojo;
  * fresa recta: hélices de corte y anillo azul;
  * broca: punta de 118°, hélices y anillo verde;
  * láser: módulo con aletas y haz violeta cuando está encendido;
  * pinza y husillo semitransparentes.
  * En planta: la huella del diámetro que corta, el vástago y el nombre.
* **Cubo de orientación** arriba a la izquierda en las vistas 3D (simulación y previsualización): clic en una cara para la vista de esa cara, en un vértice para la isométrica desde esa esquina.
* **Cámara:**
  * «Estándar»;
  * «Seguir la herramienta»: la cámara acompaña a la herramienta, y los giros, el desplazamiento y el zoom son relativos a ella. En planta la mantiene centrada.
* **Placa como la real:**
  * núcleo de FR-4 más claro y cobre en una o en las dos caras;
  * cantos con la franja de cobre arriba y/o abajo (también en la previsualización 3D);
  * si el trabajo usa el láser, el cobre aparece cubierto por la capa protectora verde, y lo expuesto, como cobre brillante.
* **Arranque de material** (activado por defecto; se puede desactivar):
  * mapa de alturas por cara (`sim::HeightMap`, en el núcleo), con hasta 2,5 millones de celdas (≈ 0,05 mm en una placa de 100 × 80 mm);
  * cada movimiento rebaja la placa con la forma real de la herramienta;
  * lo atravesado (taladros, contorno) queda hueco y se refleja en la otra cara según el eje de volteo;
  * los archivos anteriores del trabajo aparecen ya mecanizados;
  * los bordes del cobre junto a un corte se oscurecen para que las ranuras finas se vean con la placa entera a la vista.
* **Rendimiento** (versión optimizada, placa Ruthie):
  * abrir un archivo con los anteriores ya mecanizados: unas décimas de segundo;
  * durante la reproducción solo se recalcula la zona que cambia;
  * la cara que no se ve no se pinta hasta que se mira.
* «Trayectorias» queda desmarcado por defecto: con el arranque de material, la placa ya muestra el avance.

### Pruebas

| Suite | Casos | Resultado |
|---|---|---|
| `adza_core_tests` | 80 | ✅ (2 nuevos: ancho de la ranura en V, fresa recta, broca que atraviesa, láser, movimientos en el aire) |
| `adza_app_tests` | 12 | ✅ |
| `adza_ui_tests` | 6 | ✅ (clic en la casilla; material mecanizado y restaurado al volver atrás; 3D con cámara que sigue; cubo de orientación) |

### Correcciones E.2.1

* **Cubo de orientación:** los rótulos se dibujan sobre cada cara, con su perspectiva. Los ejes se trocean y se ordenan por profundidad junto con las caras, así que el cubo tapa lo que queda detrás.
* **Herramienta tapada por la placa:**
  * cada tramo de la herramienta se divide en los planos de la placa;
  * si la placa queda entre la cámara y ese tramo (prueba de intersección del rayo con la caja de la placa), se recorta por la silueta de la placa;
  * así, la parte de la broca o de la fresa dentro del material ya no se ve, y desde abajo la placa tapa la herramienta.
* Sin costuras entre los mosaicos de la textura con la cámara cercana.
* **Limitación:** QPainter no tiene búfer de profundidad. La ocultación es por piezas (correcta en los casos normales), no por píxel; la solución completa es el dibujo por GPU (ver la propuesta en la conversación).

## 12. Actualización E.3 (v0.5.3): simulación 3D de verdad

La ocultación por piezas de E.2.1 fallaba en los casos intermedios: la
herramienta seguía viéndose a través de la placa hasta que buena parte de un
tramo quedaba tapado. En lugar de seguir parcheando el dibujo con QPainter, la
vista 3D de la simulación usa ahora un **rasterizador propio con búfer de
profundidad** (`src/app/ui/Render3D.*`), que decide píxel a píxel qué está
delante.

### Placa

* Es una **malla 3D** generada del mapa de alturas de cada cara: las ranuras de
  aislamiento, los taladros, el vaciado y el contorno tienen profundidad real
  (con la exageración de Z elegida) y paredes.
* El detalle fino se conserva por píxel: el color sale de la textura del
  material (cobre, FR-4, cobre expuesto por el láser) y la luz, de las normales
  del mapa de alturas a resolución completa.
* Nivel de detalle por mosaicos de 32 celdas según la distancia a la cámara,
  con una pirámide de mínimos (una ranura fina no desaparece al alejarse) y
  «faldones» que tapan las grietas entre mosaicos de distinto detalle.
* Se descartan los mosaicos fuera de la vista; los cantos exteriores y las
  paredes de los cortes son geometría real, también vistos desde abajo.

### Herramienta

* Diseño **minimalista y translúcido**: solo la forma geométrica.
  * Fresa en V: cono de corte y vástago.
  * Fresa recta: zona de corte, transición y vástago.
  * Broca: punta, cuerpo, transición y vástago.
  * Láser: el módulo y el haz (cuando está encendido).
* Se dibuja después de lo opaco, ordenada por profundidad, con prueba de
  profundidad: la placa la tapa exactamente donde corresponde (la parte de la
  broca dentro del material no se ve; desde abajo, la placa la oculta).
* El rótulo de la herramienta solo aparece si su punta está a la vista.

### Trayectorias y ejes

Las trayectorias (opcionales) y los ejes del origen son líneas 3D con prueba
de profundidad.

### Rendimiento

* Dibujo en varios hilos (franjas de la imagen).
* Durante la reproducción o al girar la cámara se dibuja al 60 % de la
  resolución, y a resolución completa al soltar o pausar.
* Medido en el contenedor de pruebas (2 núcleos, vista de 1000 × 700, placa de
  110 × 90 mm con unos 4 millones de celdas en las dos caras):

  | Vista | Completa | Interactiva |
  |---|---|---|
  | Placa entera | ≈ 90–120 ms | ≈ 60 ms |
  | Cámara cercana, desde arriba | ≈ 250 ms | ≈ 120–145 ms |
  | Cámara cercana, desde abajo | ≈ 300 ms | ≈ 120 ms |

  En un procesador de escritorio con 8 hilos o más debería ir unas 3–4 veces
  más rápido.
* No hace falta OpenGL ni tarjeta gráfica. Si más adelante se quiere más
  fluidez, la misma malla puede pasarse a la GPU (QOpenGLWidget o Qt RHI) sin
  cambiar el resto de la simulación.

### Limpieza

Se retiró el dibujo 3D antiguo con QPainter (caras con textura en mosaico y
herramienta por tramos). La vista en planta no cambia.

### Pruebas

| Suite | Casos | Resultado |
|---|---|---|
| `adza_core_tests` | 80 | ✅ |
| `adza_app_tests` | 12 | ✅ |
| `adza_ui_tests` | 7 | ✅ (nuevo: desde abajo, la placa tapa por completo una herramienta situada encima; desde arriba, la herramienta translúcida sí se ve) |
