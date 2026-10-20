# Adza PCB Studio — contexto para continuar en otro chat

> Pega o adjunta este archivo al empezar el chat nuevo. Estado a 20/10/2026, **versión 0.9.11**, último commit `cfef83a` (rama `main`).

## 1. Objetivo

Aplicación de escritorio para **preparar, simular y fabricar PCB** con una CNC cartesiana. Junta en un solo programa lo que hacen FlatCAM (CAM) y Candle (envío a GRBL), con una experiencia tipo laminador moderno (estilo Bambu Studio).

Flujo: Gerber/Excellon → capas → placa y material → operaciones (secuencia) → G-code GRBL → simulación → calibración en la máquina (mapa de alturas, alineación) → envío por USB con pausas guiadas.

- **Máquina:** Genmitsu 3020-PRO MAX V2, GRBL 1.1h (32 bits), recorrido 300 × 200 × 180 mm. El láser usa la misma escala S que el husillo (`$30` compartido); puntero láser a S45.
- **Licencia:** MIT.

## 2. Reglas de trabajo (respetar siempre)

- **Responder siempre en español.** Toda la interfaz y la documentación están en español.
- **Seguridad primero:** confirmaciones antes de mover, encender el husillo o el láser, y avisos claros.
- **No marcar como hecho lo que no está implementado o probado.** El README distingue «probado en simulación» de «probado en la máquina real».
  - Casi todo lo de las versiones 0.8–0.9.11 **no se ha probado todavía en la máquina real**.
- **Cada cambio lleva:**
  - pruebas automáticas;
  - fila en la tabla de estado del `README.md`;
  - actualización de `docs/MAPA_DEL_CODIGO.md`;
  - subida de versión en `CMakeLists.txt`;
  - commit.
- **Autor de los commits:** «Jesús Ángel Juárez Ruiz» <juarez.ruiz.jesus.angell@gmail.com>.
  - Pie de los commits: `Co-Authored-By: Claude …` y `Claude-Session: …`, según indique el entorno.
- **Mensajes de commit** en español, con el formato `vX.Y.Z: resumen`.

## 3. Entorno y repositorio

- **Repositorio del usuario (Windows):** `C:\Users\JRSto\Documents\Aplicaciones\Adza_pcb_studio`. Rama `main`, sin remoto.
- **Herramientas:** Qt 6.11.1 con MinGW 64 bits, Qt Creator, CMake ≥ 3.16, C++17.
  - Necesita Qt Widgets, Concurrent y, opcionalmente, Serial Port.
- **Compilar:** en Release o Profile para usarlo; Debug es lento.
  - Pruebas: `ctest --test-dir build --output-on-failure` con `QT_QPA_PLATFORM=offscreen`. Son 4 suites: core, app_services, grbl_link y ui, todas pasando.
- **Flujo usado en este chat:** se trabaja en una copia en la nube y se envía un `.tgz` (CMakeLists.txt, README.md, docs, src, tests) a la carpeta `build\` del repositorio.
  - Allí se descomprime en una carpeta temporal y se copian los archivos encima.
  - Después se hace `git add` y `git commit`.
- **Candados de git:** el puente con el PC no puede borrar archivos. Quedan candados `.git/*.lock` renombrados como `.git/stale-*-lock-N` (el último es el 29). Se pueden borrar a mano.
  - Antes de copiar, revisar `git status` para no pisar cambios locales del usuario.

## 4. Arquitectura (ver `docs/MAPA_DEL_CODIGO.md`)

- **`src/core`** — C++17 puro, sin Qt:
  - `gerber`, `excellon`, `layers` (clasificador de capas);
  - `geometry` (Clipper2);
  - `cam`: `Operation.h` (tipos y `OperationSpec`), `Operations.cpp` (un generador por operación, `generateOperation`, `defaultSpec`, `checkSequence`), `Toolpath` (`linkChains`), `GrblPost` (G-code);
  - `calib`: `Calibration` (mapa de alturas, ajuste rígido, `solveEdges`), `ProbeRoutines` (sondeo), `GcodeCorrector` (aplica correcciones), `DoubleSide`;
  - `grbl` (protocolo y emulador), `machine` (`MachineProfile`, `GrblCommands`), `sim` (`VirtualCnc`), `board`, `tools`, `gcode`.
- **`src/app/services`** — Qt sin interfaz:
  - `ProjectModel`, `ProjectFile` (`.adza` = zip con JSON);
  - `CamContextBuilder`, `GcodeExport` (`applyCalibration`);
  - `MachineLink` y `GrblLink` (simulada, emulador y real);
  - `JobSender`, `JogController`, `UndoHistory`, stores de perfiles y herramientas;
  - `HeightMapHistory`.
- **`src/app/ui`:**
  - `MainWindow` (pestañas Preparar, Operaciones, Simular y Dispositivo);
  - `OperationsPage` y `OperationEditor`;
  - `CncPage` (Dispositivo) y `CalibrationPage`;
  - diálogos: `ToolChangeDialog`, `FlipDialog`, `SendJobDialog`, `MachineProfileDialog`;
  - `Theme` (QSS con tokens) e `Icons` (iconos vectoriales en texto).
- **Coordenadas:**
  - «colocado»: diseño ya colocado; Y hacia arriba; mm.
  - Trabajo: `machiningTransform(board, side)`; X0 Y0 es la esquina inferior izquierda del material.
- **Receta para añadir una operación nueva:** está en el MAPA, §9.

## 5. Funciones (resumen)

**Preparar**
- Importa Gerber RS-274X/X2, Excellon y ZIP, y clasifica las capas.
- Visor 2D por mosaicos y vista 3D.
- Placa de una o doble cara y material bruto.
- Transformaciones del diseño.
- Perfiles de máquina con sondas de continuidad y 3D.
- Biblioteca de herramientas: fresa en V, fresa recta, broca y láser.

**Operaciones**
- Tipos disponibles:
  - aislamiento;
  - vaciado;
  - perforación;
  - contorneado con pestañas;
  - **corte del área de trabajo**, con radio de esquinas;
  - **exposición láser**, para corrosión o para máscara antisoldante;
  - agujeros fiduciales;
  - **agujero de referencia del láser**;
  - pausas manuales y automáticas.
- Asistente rápido para crear la secuencia.
- Cada operación tiene sus propios avance, husillo, paso, profundidad y solapamiento:
  - en naranja si difieren de la herramienta;
  - con una flecha para volver al valor de la herramienta.
- Altura de desplazamiento propia de cada operación.
- Enlace de tramos sin subir en aislamiento y vaciado.
- Revisión del orden de la secuencia.

**Exportar y simular**
- G-code GRBL 1.1, un archivo por tramo, con LEEME.
- Simulación 2D/3D con arranque de material.

**Dispositivo**
- Conexión por USB (o simulada, o emulador).
- Movimiento con botones y teclado.
- Ceros, Home, consola y `$$`.
- Envío por conteo de caracteres, con pausa y parada segura.
- Notificaciones al estilo de Qt Creator.

**Calibración**
- **Mapa de alturas:**
  - con sonda de continuidad o 3D;
  - zona por centro y tamaño;
  - «Ajustar al área de trabajo» con desfase (aviso si sale);
  - «Ajustar a espacio PCB» (el contorneado);
  - punto de referencia;
  - historial y recuperación (icono de reloj en la barra superior, marca «Archivo recuperado»).
- **Fiduciales:** finos (a ojo) o anchos (sonda 3D).
- **Bordes con la sonda 3D:** el superior y el derecho, u opcionalmente los cuatro (centra la placa y mide su tamaño real).
- **Cara que se calibra:** es automática (la primera de la secuencia o la del archivo en curso).

**Pausa entre archivos**
- Va sola al punto de referencia; hay botón para volver si se mueve.
- Teclado activable.
- Cero Z con sonda o papel.
- Cerrar la ventana (Esc) no pierde nada: «Reanudar» vuelve a ella.
- El trabajo se regenera con las correcciones nuevas.

**Doble cara**
- Volteo guiado con soportes fijos o midiendo de nuevo.
- La zona del mapa de alturas se puede editar desde el volteo.

**Láser**
- Cambio automático de `$32`.
- Puntero (S45).
- La interfaz pasa de «Husillo / RPM» a «Láser / %».
- Origen X0 Y0 con el agujero de referencia (G10 L20).
- O alineación propia del láser marcando a mano los bordes inferior e izquierdo.

## 6. Decisiones relevantes de este chat (v0.9.6 → v0.9.11)

- **v0.9.6–0.9.7**
  - Notificaciones al estilo de Qt Creator.
  - Interpolación suave de la herramienta en vivo.
  - Parámetros propios de cada operación: la herramienta solo da los valores de partida.
  - Bordes: retirada del canto al tocarlo y sin volver a buscar el canto.
  - Subidas de sondeo ajustables.
- **v0.9.8 — Corte del área de trabajo**
  - Recorta exactamente el rectángulo del material de Proyecto, por fuera.
  - El postprocesador permite salir del material solo el radio de su fresa.
- **v0.9.9**
  - Se quitó el selector de cara.
  - La zona del mapa se define por centro y tamaño.
  - «Espacio PCB» toma el G-code del contorneado.
  - Con cuatro bordes, el diseño se centra entre bordes opuestos. Así se corrige la pequeña desviación de los taladros en doble cara.
  - El enlace de tramos solo pasa por material que la operación retira de todos modos, y solo si es más rápido que subir.
- **v0.9.10**
  - Máscara antisoldante = aberturas de la capa de máscara del diseño.
  - La alineación del láser por bordes se guarda en `SideCalibration::laserEdges` y se aplica solo a los archivos de láser de esa cara.
  - Fijar el origen con el agujero descarta los bordes marcados antes.
- **v0.9.11**
  - `effectiveLaserMaxS()` = S máxima del husillo (opción `laserSharesSpindleMax`, activada por defecto).
  - `$32` se cambia solo (`autoLaserMode`).
  - El puntero solo funciona en modo láser y se apaga al cerrar la ventana y antes de cada archivo.

## 7. Pendiente y advertencias

- **Probar en la máquina real** sobre todo:
  - la ida automática al punto de referencia;
  - el vaciado continuo;
  - los cuatro bordes;
  - el puntero y la potencia del láser con el `$30` real;
  - el origen del láser.
- **Fuera de la pausa del volteo**, ya no se pueden medir fiduciales o bordes de la cara inferior desde la calibración.
- **Ideas mencionadas, no implementadas:** un botón global (fuera de la pausa) para fijar el origen del láser.
