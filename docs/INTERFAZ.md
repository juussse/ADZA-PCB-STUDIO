# Interfaz 0.7 — estilo Bambu Studio, azul marino

Primera versión de la interfaz basada en las 8 propuestas de diseño inspiradas
en Bambu Studio. Sobre ella se irán haciendo cambios. Criterios:

* **Sin logos ni símbolos**: todo es texto (no hay iconos, flechas ▶ ⏸ ▲ ▼ ⚠ ni
  emblemas). Los avisos se distinguen por el texto («Crítico», «Aviso») y el color.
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
| **Preparar** | Barra lateral de tarjetas (Máquina, Placa y material, Capas del proyecto con «Importar», Transformaciones, Archivos importados) y el visor 2D/3D a la derecha. Reúne las antiguas pestañas Proyecto y Previsualización. | 1 |
| **Operaciones** | Asistente rápido (modo simple), secuencia, parámetros (modo experto), visor de trayectorias y **Resumen del trabajo**: tiempo total, tabla de operaciones (herramienta y tiempo), cambios de herramienta y de cara en orden, y aviso si el mapa de alturas está desactivado. | 2 y 3 |
| **Simular** | Visor, G-code y **línea de tiempo del trabajo**: un tramo por archivo con la herramienta, marcas «Cambio» / «Volteo», cabezal y clic para ir a cualquier punto. | 6 |
| **Dispositivo** | Visualizador en vivo y programa (Candle), barra de progreso con porcentaje y tiempo restante, **estado** con etiqueta de color y coordenadas en tarjetas, **Mover** con control circular (X±, Y±, origen X0Y0 en el centro), Z± y pasos 0,01 / 0,1 / 1 / 10 mm. Debajo, con un divisor ajustable: Consola, Calibración y Correcciones. | 4 |

Atajos: Ctrl+1 … Ctrl+4 cambian de pestaña. *Ver → Tema oscuro* y *Ver → Modo experto*
se guardan en la configuración.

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
