# Interfaz 0.7 — estilo Bambu Studio, azul marino

Primera versión de la interfaz basada en las 8 propuestas de diseño inspiradas
en Bambu Studio; la 0.7.1 incorpora los elementos elegidos de las 32 propuestas por
pestaña (ver «Cambios de la 0.7.1» más abajo). Criterios:

* **Sin logos**. Desde la 0.7.1 hay **iconos lineales minimalistas** en algunos
  botones (dibujados por el programa, sin archivos ni bibliotecas extra) y los textos
  largos se acortaron («Generar», «Enviar»); el texto completo queda en la ayuda
  emergente. Los avisos se distinguen por el texto («Crítico», «Aviso») y el color.
* **Azul marino** como color dominante: barra superior `#0F1B33`, botones
  principales `#1F3864`, selección `#3A64A8`, visores `#0E1A2F`.
* Colores de marca propios: no se copian los de Bambu Studio.

## Estructura

Barra superior (como Bambu): nombre de la aplicación en texto, cuatro
**pestañas de flujo**, nombre del proyecto, conmutador **Simple / Experto** y
dos botones: **Generar trayectorias** (genera toda la secuencia) y **Enviar a
la CNC…**. Debajo queda la barra de menús de siempre.

| Pestaña | Contenido | Propuesta |
|---|---|---|
| **Preparar** | Barra lateral de tarjetas (contraíble en riel con ventanas flotantes) (Máquina, Placa y material, Capas del proyecto con «Importar», Transformaciones, Archivos importados) y el visor 2D/3D a la derecha. Reúne las antiguas pestañas Proyecto y Previsualización. | 1 |
| **Operaciones** | Asistente rápido (modo simple), secuencia, parámetros (modo experto), visor de trayectorias y **Resumen del trabajo**: tiempo total, tabla de operaciones (herramienta y tiempo), cambios de herramienta y de cara en orden, y aviso si el mapa de alturas está desactivado. | 2 y 3 |
| **Simular** | Visor, G-code y **línea de tiempo del trabajo**: un tramo por archivo con la herramienta, marcas «Cambio» / «Volteo», cabezal y clic para ir a cualquier punto. | 6 |
| **Dispositivo** | Visualizador en vivo y programa (Candle), barra de progreso con porcentaje y tiempo restante, **estado** con etiqueta de color y coordenadas en tarjetas, **Mover** con una rejilla de botones (Y+ / Z+ arriba, X− · casa · X+ en el centro, Y− / Z− abajo; la casa lleva al origen X0 Y0) y pasos 0,01 / 0,1 / 1 / 10 mm. Debajo, con un divisor ajustable: Consola, Calibración y Correcciones. | 4 |

Atajos: Ctrl+1 … Ctrl+4 cambian de pestaña. *Ver → Tema oscuro* y *Ver → Modo experto*
se guardan en la configuración.

## Cambios de la 0.7.1 (propuestas elegidas)

**Barra superior** (P3): «Generar» y «Enviar» con icono, arriba a la derecha.

**Preparar** (P3 + P8)

* Barra de herramientas blanca sobre el visor: **Importar ▾** (archivos o ZIP),
  **Vista: Superior ▾** (Superior, Inferior espejada, 3D, Rejilla, Área de máquina;
  Alt+1…3), botones de icono Ajustar / Desplazar / Medir y las coordenadas del cursor
  a la derecha.
* El panel lateral se **contrae** con el botón de su cabecera y se convierte en un
  **riel de iconos** (Importar, Máquina, Placa, Capas, Colocar, Archivos y «Panel»
  para desplegarlo). Cada botón del riel abre su sección en una **ventana flotante**
  sobre el visor (se arrastra por la cabecera y se cierra con la X; al abrir otra o
  desplegar el panel, la sección vuelve a su sitio). El estado contraído se recuerda.

**Operaciones** (O4 + «Añadir» de O1 + desplegable de O2, panel derecho de O7)

* Izquierda: **Secuencia** con el botón **+ Añadir ▾** — menú con cada tipo de
  operación, su color y una descripción corta, y «Pausa (M0)» —, botones de icono
  subir / bajar / duplicar / eliminar, «Generar todas», Simular y Exportar; debajo, el
  resumen del trabajo. Cara y estado pasan a la ayuda emergente de cada fila y al
  panel derecho.
* Centro: visor de trayectorias.
* Derecha: **panel de la operación** seleccionada — cabecera con color, nombre, cara,
  estado y tiempo; **buscador de parámetros**; secciones plegables General,
  Herramienta, Corte, Pestañas de sujeción, Láser, Avances, Pausa y Resultado (solo las
  que corresponden al tipo); botón «Generar trayectorias».
* El desplegable de herramienta agrupa las de la biblioteca **por tipo** (encabezados
  no seleccionables). «Avances» muestra avance XY/Z, profundidad por pasada y husillo
  de la herramienta (se cambian en la biblioteca).
* Modo simple: asistente rápido a la izquierda y sin panel derecho.

**Simular** (S1 + barra de S4)

* Visor a pantalla completa con controles superpuestos: programa (desplegable,
  regenerar, abrir G-code) arriba a la izquierda y barra vertical Planta / 3D / Seguir
  la herramienta / Ajustar / G-code.
* **Ventana flotante del G-code**, desacoplable en una ventana aparte, con los datos
  de la línea en curso (línea, movimiento, X, Y, Z, avance, husillo, herramienta) y
  pestañas G-code, Archivos y Vista (arranque de material, trayectorias, rápidos,
  exagerar profundidad, cámara).
* Barra inferior: **línea de tiempo coloreada por operación** (aislamiento cian,
  taladros amarillo, contorno naranja, vaciado verde, fiduciales morado, láser rosa),
  inicio / reproducir / siguiente, tiempo, estado, velocidad y «Ensayo completo».

**Dispositivo** (máquinas de D2, distribución y consola de D1)

* Columna izquierda **Máquinas**: la máquina simulada (conectada, para ensayar) y el
  perfil activo (sin conexión), botón **Conectar** — avisa de que la conexión real llega
  en la Etapa G; no se simula una conexión que no existe — y el resumen de correcciones.
* Centro: visualizador y programa con botones de icono. Derecha: Estado, Mover y las
  pestañas Consola (oscura, con botón de enviar), Calibración y Correcciones.
* Botones nuevos de **cero de trabajo** en la posición actual: **X0**, **Y0**, **XY0** y
  **Z0** (`G10 L20 P1 …`), además de «Z con sonda» (continuidad). No se aceptan mientras
  se envía un programa. Z0 a mano cuenta como cero Z hecho, con un aviso de que no tiene
  la precisión de la sonda.

## Calibración por pasos (propuesta 5)

Encima de la calibración hay un indicador de pasos: **Sonda → Cero Z → Mapa de
alturas → Alineación → Revisar**. Cada paso se marca hecho (círculo relleno), actual
(contorno azul) o pendiente según lo medido en la cara elegida; con un clic se
salta a su pestaña (Revisar abre Correcciones). El paso «Cero Z» se da por hecho al
fijar el cero con la sonda de continuidad o al medir el mapa con ella.

## Diálogo «Enviar a la CNC» (propuesta 7)

Se abre con el botón de la barra superior o con «Enviar…» en Dispositivo. Vuelve a
generar el trabajo del proyecto con las correcciones al día y muestra:

* **Trabajo**: archivos en orden con herramienta, tiempo y cara; cambios de herramienta,
  volteos, tiempo total, material y máquina.
* **Correcciones**: mapa de alturas, alineación (Ninguna / Fiduciales / Bordes) y
  alineación compartida entre caras. Al cambiarlas se regenera el G-code en el momento.
* **Avisos** de calibración. Un aviso crítico (p. ej. mapa desactivado) exige marcar
  «Entiendo el riesgo…».
* **Antes de empezar**: las comprobaciones de seguridad del primer archivo.

El botón dice cuántas comprobaciones faltan y solo se activa con todas marcadas. Los
archivos siguientes pasan, como antes, por la ventana de cambio de herramienta y su
lista de seguridad. Un G-code externo se envía tal cual (sin correcciones).

## Modo simple y experto (propuesta 8)

* **Simple**: en Operaciones aparece el **asistente rápido** — ¿qué fabricar? (placa de
  una cara, de doble cara o solo taladrar) y la calidad del aislamiento (rápida 1
  pasada, normal 2, fina 3 con más solape) — y se ocultan el editor de parámetros,
  las transformaciones del diseño, la tabla de archivos importados, las opciones
  avanzadas de la simulación y del control (posición de máquina, montar sonda o
  herramienta, paso libre).
* **Experto**: todo visible.

El asistente sustituye la secuencia (pregunta antes si ya hay operaciones) y la genera.
Doble cara: cambia la placa a doble cara si hace falta y coloca 4 fiduciales en las
esquinas si no los hay; crea fiduciales, aislamiento y taladrado arriba, aislamiento
y contorno abajo.

## Pendiente / ideas para las siguientes iteraciones

* Miniatura del trabajo en el diálogo de envío (ahora solo texto).
* Selector de máquina real en el diálogo de envío (llega con la conexión, Etapa G).
* Ajustes en marcha de avance y husillo (overrides de GRBL), cámara: Etapa G.
* Panel de mensajes: decidir si se oculta en modo simple.

## Capturas de verificación

`Adza_pcb_studio --captura f.png --pestana <0-3> [--tema oscuro] [--modo simple]`.
