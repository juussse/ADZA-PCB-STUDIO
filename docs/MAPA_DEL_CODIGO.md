# Mapa del código — Adza PCB Studio (v0.14.10)

Este documento dice **dónde está cada archivo, qué hace y dónde tocar** para cambiar
algo. Está pensado para adaptar el programa a tu gusto sin tener que leerlo entero.

* Las referencias son a **funciones y nombres de objeto** (`objectName`), no a números de
  línea, porque los números cambian con cada versión. Para llegar rápido: en Qt Creator,
  `Ctrl+K` y escribe el nombre de la función (p. ej. `CncPage::toggleSpindle`), o
  `Ctrl+Shift+F` para buscar un texto en todo el proyecto (p. ej. `"pasoMover"`).
* Los informes de cada etapa (`docs/ETAPA_*.md`) explican **por qué** se hizo cada cosa;
  este mapa explica **dónde** está.

---

## 1. Cómo está organizado

El programa tiene tres capas. Cada una solo usa la de debajo:

```
 main.cpp                       arranque, opciones de línea de órdenes, abrir .adza
    │
 src/app/ui/        (Qt Widgets)  ventanas, pestañas, visores, diálogos, tema
    │
 src/app/services/  (Qt Core)     proyecto, importar, exportar, enlace con la CNC,
    │                             guardar/cargar, deshacer, perfiles, herramientas
 src/core/          (C++17 puro)  Gerber, Excellon, geometría, CAM (trayectorias),
                                  postprocesador GRBL, simulación, calibración, GRBL
```

* **`src/core`** no conoce Qt: es la lógica de fabricación. Si quieres cambiar **cómo se
  calcula** algo (trayectorias, G-code, mapa de alturas…), es aquí.
* **`src/app/services`** une el núcleo con la aplicación: guarda el estado del proyecto
  (`ProjectModel`), lanza cálculos en segundo plano, lee y escribe archivos, habla con la
  máquina.
* **`src/app/ui`** es lo que se ve. Si quieres cambiar **cómo se ve o dónde está** un
  botón, es aquí.

### Flujo de datos típico

```
Archivos Gerber/Excellon/ZIP
   → ImportService (lee, interpreta con core/gerber y core/excellon, clasifica la capa)
   → ProjectModel (capas, placa, colocación, secuencia de operaciones)
   → OperationsPage → core/cam/Operations (trayectorias, en segundo plano)
   → GcodeExport → core/cam/GrblPost (G-code dividido en archivos)
   → SimulationPage (core/gcode/GcodeProgram + core/sim/MaterialSim)
   → CncPage / JobSender → MachineLink (GRBL real por serie, o máquina simulada)
        con correcciones de calibración (core/calib/GcodeCorrector)
```

### Bibliotecas que se compilan (CMake)

| Destino | Contenido | Definido en |
|---|---|---|
| `adza_core` | todo `src/core` | `src/core/CMakeLists.txt` |
| `adza_app_services` | `src/app/services` | `src/app/CMakeLists.txt` |
| `adza_app_ui` | `src/app/ui` | `src/app/CMakeLists.txt` |
| `Adza_pcb_studio` | el ejecutable (`main.cpp`) | `src/app/CMakeLists.txt` |
| `adza_core_tests`, `adza_app_tests`, `adza_link_tests`, `adza_ui_tests` | pruebas | `tests/CMakeLists.txt` |

**Si añades un archivo `.cpp`/`.h` nuevo**, agrégalo a la lista del `add_library`
correspondiente en `src/core/CMakeLists.txt` o `src/app/CMakeLists.txt` y vuelve a ejecutar
CMake (Compilar → Ejecutar CMake).

---

## 2. Raíz del repositorio

| Archivo | Propósito |
|---|---|
| `CMakeLists.txt` | Proyecto principal. **Aquí está la versión** (`project(... VERSION 0.9.6 ...)`), las opciones `ADZA_BUILD_APP`, `ADZA_BUILD_TESTS`, `ADZA_OPTIMIZE_CORE_IN_DEBUG`, la búsqueda de Qt 6 (Core, Gui, Widgets, Concurrent; SerialPort opcional) y la biblioteca `miniz`. |
| `README.md` | Presentación, tabla de estado por versión, cómo compilar. |
| `LICENSE` | Licencia MIT. |
| `empaquetar_windows.bat` | (en tu copia de Windows) **Compila en Release desde el código actual** (CMake de Qt, carpeta `build\Desktop_Qt_6_11_1_MinGW_64_bit_Release`) y crea `AdzaPCB_portable\` (con `VERSION.txt`) y `AdzaPCB_portable.zip` con `windeployqt` y las DLL de MinGW, para llevar el programa a otra PC. Si la compilación falla, o hay un `Adza_pcb_studio.exe` abierto desde esa carpeta o desde el paquete, se detiene sin empaquetar (antes solo copiaba el `.exe` que hubiera en la carpeta Release, aunque fuera viejo). |
| `.gitignore` | Excluye `build/`, el portable y el ZIP. |
| `docs/` | Documentación (ver §8). |
| `external/` | Bibliotecas de terceros incluidas (ver §7). |
| `src/` | Código fuente. |
| `tests/` | Pruebas automáticas (ver §6). |

---

## 3. `src/core` — núcleo (sin Qt)

Unidades siempre en **mm**, mm/min y RPM. Eje Y **hacia arriba** (como Gerber y la CNC);
la inversión para la pantalla solo ocurre en los visores.

### `src/core/Diagnostics.h`
`Severity` (Info / Warning / Error) y `Diagnostic`: el tipo de mensaje que devuelven
validaciones e intérpretes. La interfaz los convierte en notificaciones.

### `src/core/geometry/` — geometría 2D
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `Geometry.h/.cpp` | Puntos, trayectorias (`Path`, `Paths`), `BBox`, uniones/restas/intersecciones (Clipper2), desplazamientos, círculos, rectángulos, estadios, islas, lazos, envolvente convexa y `Transform2D`. `kDefaultArcTolerance` = error de cuerda al aproximar arcos. | Cambiar la precisión con que se aproximan los arcos (`kDefaultArcTolerance`), o añadir una operación geométrica nueva. |

### `src/core/gerber/` — archivos Gerber
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `GerberLayer.h` | Resultado de interpretar un Gerber: regiones de cobre, trazos (`Stroke`), estadísticas, unidades. `looksLikeGerber()`. | Añadir datos que quieras conservar de cada capa. |
| `GerberParser.cpp` | Intérprete RS-274X / X2: aperturas, D01/D02/D03, regiones G36/G37, polaridad, interpolación circular, atributos `%TF`. | Soportar un comando que hoy se ignora o se reporta como desconocido (los mensajes «Comando desconocido» salen de aquí). |
| `ApertureMacro.h/.cpp` | Macros de apertura `%AM`: expresiones, primitivas y su forma. | Una macro de algún programa de diseño que no se dibuje bien. |

### `src/core/excellon/` — taladros
| Archivo | Qué hace |
|---|---|
| `DrillLayer.h` | Herramientas, agujeros (`DrillHit`) y ranuras (`DrillSlot`) de un Excellon; metalizado. |
| `ExcellonParser.cpp` | Intérprete Excellon: cabecera `M48`, unidades/formato, `T`, coordenadas, ranuras `G85`/`G00-G01` con `M15/M16`. `looksLikeExcellon()`. |

### `src/core/layers/LayerClassifier.h/.cpp` — ¿qué capa es?
Decide si un archivo es cobre superior, inferior, máscara, serigrafía, contorno, taladros…
usando el atributo `%TF.FileFunction`, la extensión (`.gtl`, `.gbl`, …) y el nombre
(`F_Cu`, `B_Cu`, `Edge_Cuts`…). Devuelve también la **confianza**.
**Tocar para:** que reconozca las extensiones o nombres de tu programa de diseño (tabla de
extensiones dentro del `.cpp` y la función `classify`).

### `src/core/board/` — placa y material
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `BoardSetup.h/.cpp` | Material bruto (tamaño, espesor, margen, origen), una o dos caras, cara de cobre, eje de volteo; `validate()` contra la máquina. Explica los **sistemas de coordenadas**. | Valores por defecto del material o nuevas comprobaciones. |
| `WorkMaterial.h/.cpp` | **Modo de trabajo** (`WorkMode`: PCB o Sender estándar) y **material base** del modo estándar (`WorkMaterial`: tipo, ancho, largo, altura; X0 Y0 en la esquina inferior izquierda, Z = 0 en la superficie); `probesFor()` (madera, plástico y otros: solo sonda 3D; metal: continuidad y 3D); `validate()` contra el recorrido de la máquina. | Tipos de material, valores por defecto, qué sondas admite cada tipo. |
| `Placement.h/.cpp` | Rotación/desplazamiento del diseño y `machiningTransform()` (espejo de la cara inferior + origen en la esquina del material). Contiene el diagrama de la cadena de coordenadas. | Cambiar dónde queda el origen de trabajo (X0 Y0). |
| `Fiducials.h/.cpp` | Agujeros fiduciales: `suggestFiducials()` (posiciones sugeridas, asimétricas a propósito), diámetros por defecto finos/anchos. | Otra disposición sugerida o diámetros por defecto. |

### `src/core/tools/Tool.h/.cpp` — herramientas
Tipos (fresa en V, fresa recta, broca, láser), diámetro nominal vs. **ancho efectivo a una
profundidad** (`effectiveWidthAt`), validación y **`defaultToolLibrary()`** (la biblioteca
con la que arranca el programa la primera vez).
**Tocar para:** cambiar las herramientas por defecto o añadir un tipo nuevo.

### `src/core/machine/` — máquina
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `MachineProfile.h/.cpp` | Perfil de máquina (recorridos, velocidades, aceleraciones, husillo máx., láser) y sondas (`ProbeConfig`: continuidad / 3D). **`genmitsu3020ProMaxV2()`** es el perfil de fábrica de tu máquina; `defaultContinuityProbe()`, `default3DProbe()`. | Valores de fábrica de la máquina o de las sondas. |
| `GrblCommands.h/.cpp` | Texto de órdenes manuales: `jog` (`$J=`), ir a Z, ceros (`G10 L20`), secuencia de sonda Z (`probeZ`) y cero con papel (`paperZero`). | Cambiar cómo se mide el cero Z (velocidades, retroceso, segunda pasada). |

### `src/core/cam/` — operaciones y G-code
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `Operation.h` | `OperationType` (Aislamiento, Vaciado, Perforación, Contorno, Láser, Pausa, Fiduciales), `OperationSpec` (todos los parámetros de una operación), `CamContext`, `OperationResult`, `OperationGenerator` (interfaz). | Añadir un parámetro a una operación (campo en `OperationSpec`). |
| `Operations.cpp` | **Un generador por operación**: `IsolationGenerator`, `ClearingGenerator`, `DrillingGenerator`, `ContourGenerator`, `WorkAreaGenerator` (corte del área de trabajo: rectángulo del material con `cornerRadius`; comparte con el contorneado `cutRegionThrough()`), `LaserGenerator` (corrosión o máscara antisoldante según `laserPurpose`; la máscara usa `CamContext::maskTop/maskBottom`), `LaserRefHoleGenerator` (agujero de referencia del láser, `laserRefHolePosition()`), `FiducialGenerator`, `PauseGenerator`; el registro `operationRegistry()`; la validación común `generateOperation()`; **`defaultSpec()`** (parámetros por defecto de cada operación y qué herramienta elige); `checkSequence()`. | Cambiar cómo se calcula una trayectoria; valores por defecto de cada operación; **añadir una operación nueva** (ver §9). |
| `Toolpath.h/.cpp` | Trayectorias (`CutChain`, `DrillHole`), estadísticas (longitud, tiempo), área barrida, **orden de cadenas y taladros** (`orderChains`: vecino más cercano con distancias exactas y entrada por el punto más próximo de los lazos, también los apilados por niveles, `CutChain::loopLevels`; `orderDrills`) y **enlace de tramos sin subir** (`linkChains`: une dos tramos seguidos cuando el camino entre ellos va por material que la propia trayectoria retira y es más rápido que subir, con aceleraciones y el margen `LinkParams::preferDown`; si en recto toca el cobre, busca un rodeo con `routeInside()`; lo usan el aislamiento y el vaciado desde `generateOperation()`). | Cambiar el orden en que se recorren pistas o agujeros; el criterio para enlazar sin subir (`linkChains`). |
| `GrblPost.h/.cpp` | **Postprocesador GRBL 1.1**: `postProcessGrbl()` convierte la secuencia en archivos de G-code (cabecera, altura segura, bajadas, M3/M5, láser M4), dividiendo en cada pausa, cambio de herramienta o de cara. Entre tramos de una operación sube a su `travelZ` (altura de desplazamiento; 0 = la segura de la máquina). `PostOptions` = opciones. | Cambiar el **texto del G-code** (cabecera, comentarios, decimales, orden de M3/G0, altura segura). |

### `src/core/gcode/GcodeProgram.h/.cpp` — leer G-code
Lector/validador de G-code GRBL y **planificador** de movimientos (aceleración trapezoidal,
desviación de unión): da los tiempos para la simulación y la estimación de duración.
`formatNumber`, `formatDuration`, `asciiComment`. `arcPoints()`: puntos de un arco G2/G3 en el plano G17, G18 o G19
(como GRBL, con hélice en el eje restante); la usan el lector y `transformProgram()`.
**Tocar para:** soportar otra orden en la simulación, o ajustar la estimación de tiempo.

### `src/core/gcode/StandardJob.h/.cpp` — G-code externo (modo Sender estándar)
`rewriteToolChanges()`: cada M6 pasa a «M5 M0» en la misma línea (pausa para cambiar la herramienta a mano), con aviso.
`checkAgainstStock()`: advertencias que permiten enviar (corta fuera del material, lo atraviesa, G0 dentro del material,
avanza con el husillo parado, avance o S por encima de la máquina, programa más grande que su recorrido). Lo que GRBL
rechazaría lo marca `parseProgram()` como error y bloquea el envío.
`programTools()`: herramientas del programa (cabecera de Fusion y palabras T) por línea; `defaultProgramTool()` (Ø3,175 si no constan).
**Tocar para:** cambiar qué se comprueba del G-code externo o el texto de los avisos.

### `src/core/gcode/Transform.h/.cpp` — colocar el G-code en el material (modo Sender estándar)
`JobTransform` (desplazar, girar, espejar, escalar), `makeAffine()` (alrededor de un pivote), `transformProgram()`
(reescribe X/Y/I/J/R línea a línea; G2 ↔ G3 con espejo; G90/G91 y G20/G21; los arcos G18/G19 girados, espejados o
escalados pasan a tramos G1 con `arcPoints()`; `lineMap` da la línea original de cada línea escrita) y `feedBounds()` (caja de lo que corta).
**Tocar para:** una transformación nueva o cambiar qué órdenes se transforman.

### `src/core/sim/` — simulación
| Archivo | Qué hace |
|---|---|
| `MaterialSim.h/.cpp` | Mapa de alturas de la placa que la herramienta va rebajando con su forma real (V, recta, broca 118°, láser). |
| `VirtualCnc.h/.cpp` | Máquina **virtual** con GRBL simplificado y una placa «real» desplazada, girada, inclinada y con agujeros: sirve para ensayar calibración y cambios de herramienta sin la CNC. `$H` = home. `lastMotion()`: de dónde a dónde fue la última orden y a qué avance (lo usa el enlace simulado para moverse en el tiempo). |

### `src/core/calib/` — calibración (Etapa F/H)
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `Calibration.h/.cpp` | Estructuras de mapa de alturas, fiduciales y bordes; ajuste rígido (`fitRigid`), rectas, círculo por 3 puntos, avisos de calibración (`correctionNotices`). Tramo propio de cada borde: `EdgeSettings::spans` con `edgePointCount()`, `edgeRange()`, `edgeFirstIndex()` (índices de `active` por borde). Puntos activables: `HeightGrid::active`, `scattered()`, `prepareScattered()`, `mesh()` (triangulación `delaunay()` de los puntos medidos; `interpolateMesh`), reglas `heightSelectionProblem()` y `edgeSelectionProblem()`, puntos previstos de los bordes `edgePlanPoints()`, selección guardada `PointSelection` (`SideCalibration::heightSelection`, `edgeSelection`). Extensión del mapa: `HeightGrid::extend`, `maxExtension()` (min(20 mm, 25 %)), `surfaceFit()` (`SurfaceFit`: plano o cuadrática por mínimos cuadrados), `interpolate()` fuera de lo medido (transición `smoothstep`), `inMeasured()`, `inExtrapolated()`, `extrapolatedZone()`; aviso «zona extrapolada» en `correctionNotices()` (usa `JobArea::cutPoints`). | Umbrales de los avisos («desplazamiento grande», etc.); reglas de la selección de puntos. |
| `ProbeRoutines.h/.cpp` | **Rutinas de sondeo**: `probeHeightMap` (con punto de referencia, centro por defecto), `probeHoleCenter`, `probeEdges` (bordes superior y derecho; con `EdgeSettings::allEdges`, también inferior e izquierdo y `solveEdges` de 4 bordes centra la placa). Empiezan con `Prober::findSurfaceHere()` (G38.3 hacia abajo desde donde está la sonda, como mucho `RoutineContext::surfaceSearch`; sin suponer el cero Z) y `liftOverBoard()`; las alturas de la rutina son relativas a la superficie medida (`RoutineResult::surfaceZ`). Usan G38.3 rápido + G38.2 lento; junto al canto, `Prober::guarded()` (G38.3, nunca G0). `edgeRequiredRetreat()` / `edgeExpectedDeviation()`: distancia de salida mínima (radio + desviación + 2 mm). `RoutineContext::point` (puntos pendientes/medidos/fallidos) y `RoutineContext::command` (cada orden con su respuesta) para dibujar y registrar; `Prober::setWhere()` pone el borde y el punto en los errores. | Velocidades, número de toques, orden de la rejilla, punto de referencia, margen de la distancia de salida. |
| `gcode/Tabs.h/.cpp` | **Lengüetas** en los contornos que atraviesan: `addTabs(text, TabOptions)` (contornos bajo la lengüeta, reparto en tramos rectos de la primera vuelta, reescritura de los G1 que pasan por ellas en todas las pasadas). Se aplica en `buildStandardJob()` antes de colocar el programa (datos `GcodeSource::tabs`, `tabCount`, `tabLength`, `tabHeight`; panel `lenguetas`/`numLenguetas`/`largoLenguetas`/`altoLenguetas`; visor `PcbViewer::setStandardTabs`). | Reparto, márgenes de esquina. |
| `Sections.h/.cpp` | **Corte por secciones** (placa mayor que la máquina): `splitTrajectories()` (trayectorias del programa), `remapDone()` (al recargar un programa, lo hecho emparejado por geometría), precisión de los fiduciales (`fiducialSeparation()`, `sectionEdgeError()`, `planEdgeError()`, `kFiducialSigma`; regla de `checkSectionPlan()`; «Sugerir» en la franja de cruce con `suggestFiducialsInOverlap()`; etiqueta `precisionFiduciales` en `SectionPanel`), plan de corte `cutPlanSteps()` (`PlanStep`: clave, aviso, crítico; estrategia `SectionPlan::strategy`, orden a mano `SectionPlan::manualOrder`) y `placementsOf()`, en Preparar `SectionPanel::planSteps()` (tabla `planCorte`, `subirPaso`/`bajarPaso`, `ordenAutomatico`, `estrategiaCorte`) y en Dispositivo `CncPage::loadSectionJob` (primer tramo de la sección), `classifyPieces()` (`OpKind`: taladro, otro, pasante), `groupPieces()` (operaciones = tramos consecutivos) / `orderGroups()` (automático: taladros primero, pasante al final, herramienta montada) / `toolChanges()` / `plannedCutOrder()` («No mezclar»; sin pausa con la misma herramienta en `CncPage::continuePending`; volver a cortar con `sectionsView(..., ignoreDone)` y `incluirHecho`; contacto en la pared `HoleParams::contactDepth` ← `SectionPlan::wallContact`, campo `contactoPared`, taladrado `fiducialDrillDepth(T, r, h)` o a mano con `SectionPlan::drillDepth` (campo `profundidadFiduciales`, `CalibrationPage::fiducialDrillDepthMm()` y `drillDepthWarnings()`); datos `SectionPlan::programOrder`, `noMixPrograms`, `lastCutProgram`, `lastCutTool`; en `CncPage::loadSectionJob` con `noMixFlags()` y `noteLastCut()`, y en `SectionPanel` los campos `ordenProgramas`, `noMezclarProgramas` y `ordenCorte`), `destroysFiducial()`, `assignSections()` (trozos: cada trayectoria entera a la primera sección que la contiene —las que pasan por un fiducial, a la última—; si no cabe en ninguna, `splitTrajectory()` la parte en el borde de las secciones con el radio de la herramienta y añade el traslape `SectionPlan::overlap`; resultado en `SectionAssignment::pieces`, struct `Piece`), `sectionsKey()` (firma de lo que decide los trozos), `checkSectionPlan()` (recorrido $130/$131, fiduciales al alcance), `nominalPlacement()`, `sectionProgram()` (programa de una sección: los trozos enteros copian sus líneas —nunca las G28/G30—, los partidos y los que tienen tramos en G91 se escriben en G1 absoluto con su entrada; estado por línea `incremental`, `known`, `homeLine`; `lineTrajectory` = trozo de cada línea), `trajectoriesConfirmed()` (trozos hechos tras una interrupción), `programsKey()`. Taladrado de los fiduciales: `fiducialDrillDepth()`, `fiducialDrillProgram()` con `FiducialDrillOptions` (broca, o fresa en hélice con anillos para vaciar). Los datos (`Section`, `SectionPlan`) están en `Calibration.h` (`ProjectCalibration::sections`). | Margen alrededor de los fiduciales (`destroysFiducial`), alturas de entrada (`sectionProgram`), comprobaciones del plan. |
| `GcodeCorrector.h/.cpp` | Aplica alineación y mapa de alturas al G-code final (`applyCorrections`), troceando los G1. | Longitud de troceo o interpolación del mapa. |
| `DoubleSide.h/.cpp` | Doble cara: instrucciones de volteo, comprobación del eje (`checkFlip`), simetría del patrón. | Textos de las instrucciones de volteo. |

### `src/core/grbl/` — protocolo GRBL
| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `GrblProtocol.h/.cpp` | Lectura de `<estado>`, `ok`, `error:N`, `ALARM:N`, `$$`, `$#`; **textos en español** de errores (`errorText`) y alarmas (`alarmText`); descripción de los ajustes `$` (`knownSettings`). | Traducir o aclarar un mensaje de error o alarma de GRBL. |
| `GrblStreamer.h/.cpp` | Envío por conteo de caracteres (búfer de 128 bytes). | Tamaño del búfer si usas otra placa controladora. |
| `GrblEmulator.h/.cpp` | Emulador de GRBL 1.1h por bytes (para pruebas y ensayo sin máquina). | — |

---

## 4. `src/app/services` — servicios (Qt sin interfaz)

| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `ProjectModel.h/.cpp` | **Estado del proyecto abierto** (también el plan de secciones: `sectionPlan()`, `setSectionPlan()`, señal `sectionsChanged`): capas (`LayerItem`), placa, colocación, secuencia de operaciones (`OperationItem`), fiduciales, calibración por cara. Emite señales cuando algo cambia (los visores y pestañas se actualizan con ellas). `defaultColor()` = **color por defecto de cada tipo de capa**; también el color de cada tipo de operación. `snapshot()/restore()` para deshacer. | Colores por defecto de capas y operaciones; nuevos datos del proyecto (añadirlos aquí y en `ProjectFile` y `snapshot`). |
| `ProjectFile.h/.cpp` | Guardar/abrir **`.adza`** (un ZIP con `project.json` + copia de los archivos importados). | Añadir campos al archivo del proyecto (leer y escribir en las dos funciones). |
| `ImportService.h/.cpp` | Importar: lee archivos/ZIP, detecta formato, interpreta (núcleo), clasifica y prepara la geometría. Seguro en segundo plano. `ImportMessage` = mensaje que acaba como notificación. | Mensajes de importación; formatos nuevos. |
| `ArchiveReader.h/.cpp` | Lectura de ZIP (miniz). | — |
| `CamContextBuilder.h/.cpp` | Prepara las entradas del CAM (cobre, contorno, taladros) ya colocadas. | Cómo se obtiene el contorno de la placa. |
| `ToolpathGraphics.h/.cpp` | Forma dibujable de una trayectoria, compartida entre visores. | — |
| `GcodeExport.h/.cpp` | Junta la secuencia y llama al postprocesador; zonas de corte y avisos de calibración; `applyCorrectionsTo…`. | Nombres de los archivos exportados. |
| `MachineLink.h/.cpp` | Interfaz común del enlace con la máquina; `SimulatedMachineLink` (máquina simulada; `sendSync()` reproduce cada movimiento en el tiempo con `setTimeFactor()` —el factor de «Simulación» de Dispositivo— y `setRapidRates()`, posiciones intermedias en `workPosition()` y «?», `stopMotion()` lo deja donde está; `setForceInstant()` para las pruebas); `LinkGrblIO` (puente para las rutinas de sondeo). | Duración de los movimientos simulados (`playMotion`). |
| `GrblLink.h/.cpp` | **Conexión real por puerto serie** (`SerialTransport`, requiere Qt SerialPort) o con el emulador; saludo, `$$`, `$#`, estado 5 veces por segundo, alarmas. | Frecuencia de consulta de estado, tiempos de espera, baudios. |
| `JobSender.h/.cpp` | Envío del programa línea a línea con estado por línea; se detiene ante error o alarma. | Comportamiento ante errores durante el envío. |
| `HeightMapHistory.h/.cpp` | **Historial de mapas de alturas**: cada mapa medido (y el que se borra o se sustituye) se guarda en su archivo JSON en la carpeta de datos (`mapas_altura`); `list()`, `load()`, `save()`. Se conservan los 40 más recientes. Lo usan `CalibrationPage` (al medir o borrar) y el botón de recuperación de la barra superior (`MainWindow::fillHeightMapRecovery`, `recoverHeightMap`). | Cuántos mapas se guardan (`kMaxRecords`), dónde, qué se muestra en el menú (`HeightMapRecord::label`). |
| `UsageLog.h/.cpp` | **Registro de uso** (monitoreo del flujo de trabajo): un archivo JSON Lines por sesión en `registro_uso` (carpeta de datos). `start()`/`stop()`, `log(tipo, datos)` (seguro entre hilos; añade hora, ms desde el inicio, orden y página), `setPage()` (anota el cambio de página con el tiempo en la anterior), `installMessageHandler()` (qWarning/qCritical → `error_qt`). Reporte: `summaryJson()`, `summaryMarkdown()`, `exportReport()` (ZIP). Atajo `usage(tipo, datos)`. | Qué se guarda en cada línea, cuántas sesiones se conservan (`kMaxSessions`), qué incluye el resumen. |
| `JogController.h/.cpp` | Movimiento continuo con el teclado (`$J=` cortos + cancelar 0x85 al soltar). `JogKeys` = **teclas por defecto** (flechas, RePág/AvPág) y avances. | Teclas por defecto, adelanto máximo, reducción con Mayús. |
| `MachineProfileStore.h/.cpp` | Guarda perfiles de máquina como JSON (uno por archivo). | — |
| `ToolLibraryStore.h/.cpp` | Guarda la biblioteca de herramientas (`tools.json`). | — |
| `UndoHistory.h/.cpp` | Deshacer/rehacer por instantáneas, agrupando cambios seguidos (450 ms). | Tiempo de agrupación o número máximo de pasos. |

---

## 5. `src/app/ui` — interfaz

### 5.1 Ventana principal y elementos comunes

| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `MainWindow.h/.cpp` | **Ventana principal**. `buildTopBar` (barra azul con las pestañas Preparar / Operaciones / Simular / Dispositivo y el selector de máquina), `buildPreparePage`, `buildOperationsPage`, `buildRail` (barra lateral), `buildViewerPane`, **`buildMenus`** (Archivo, Edición, Ver… y sus atajos), barra de estado (en el constructor: coordenadas, medida, máquina, CNC y el botón de notificaciones), importar, abrir/guardar, deshacer, tema, modo simple/experto, **modo de trabajo** (`setWorkMode`, `applyWorkMode`: interruptor PCB / Sender estándar, velo verde, secciones de Preparar según el modo con `SideSection::modes` y `refreshSectionVisibility`, animaciones `animateVisible` y `fadeIn`), arrastrar y soltar archivos. | Menús y atajos; orden o nombre de las pestañas (`titles` en `buildTopBar`); qué hay en la barra de estado; tamaño inicial de la ventana. |
| `Theme.h/.cpp` | **Colores y estilo de toda la aplicación.** `light()` y `dark()` = paletas (tokens `@panel`, `@text`, `@accent`, `@border`…); `styleSheet()` = hoja de estilos QSS con todos los selectores (`QPushButton[rol="primario"]`, `QFrame#notificacion`, `QPushButton[jog="true"]`…). Funciones de color para lo que se dibuja a mano (`viewportBackground()`, `track()`…). `setRole()` y `markExpert()`. | **Cambiar colores, bordes, tamaños de letra, redondeos de cualquier control.** Un color cambiado en `light()`/`dark()` afecta a todo lo que usa ese token. |
| `Icons.h/.cpp` | Iconos lineales dibujados con trazos tipo SVG (tabla de nombres → trazo en 24×24). | Añadir un icono: una línea en la tabla, p. ej. `{"bell", "M6 16V11…"}`. |
| `Controls.h/.cpp` | Controles propios: `installWheelGuard()` (la rueda solo cambia un campo si antes se hizo clic; ventanas emergentes que caben en la pantalla), `GeometryShield`, `FitScrollArea`, **`JogPad`** (botones de mover con las casas *home* y *work*), `StepIndicator`, `JobTimeline` (línea de tiempo del trabajo), `FloatingPanel`, **`GradientVeil`** (velo en degradado de la parte superior de la ventana, con aparición animada; modo Sender estándar). | Disposición o tamaño de los botones de mover (`JogPad`); comportamiento de la rueda del ratón. |
| `Notifications.h/.cpp` | **Notificaciones** estilo Qt Creator: tarjetas abajo a la derecha con barra de gravedad. `Notification` (una tarjeta), `NotificationCenter` (la columna), `NotificationBar`. Duración en el constructor de `Notification` (`lifeMs_`: info 6 s, aviso 12 s, error fijo); colores en `severityColor()`; ancho y máximo en `kWidth` y `kMax` (`.h`); agrupación de mensajes en `notifyMessages()`. | Duración, ancho, colores, posición (`place()`), cuántas se ven a la vez. |
| `UsageMonitor.h/.cpp` | **Monitor del flujo de trabajo**: filtro de eventos de toda la aplicación que pasa a `UsageLog` los clics, menús, atajos, listas, pestañas internas, valores editados, ventanas (con duración y resultado), interacción con los visores (en ráfagas de 1,5 s), inactividad (> 90 s) y primer/segundo plano. `describe()` identifica un control (texto, nombre interno, ayuda, ubicación). Se crea en `main.cpp`; las operaciones con significado propio se anotan en `MainWindow` (`usage("operacion", …)`), y los errores en `MessagesPanel::addMessages` y `NotificationCenter::notify`. | Qué controles se observan (`hook()`), qué cuenta como visor (`isViewer()`), umbral de inactividad (`kIdleSeconds`). |
| `kit/CommandRegistry.h/.cpp` | **Registro único de comandos** (rediseño v0.13): `add(spec, acción)` crea y registra un comando (id, nombre, icono, atajo por omisión, pestaña y grupo de la cinta, línea de ayuda); `adopt()` pasa al registro una acción existente; `setShortcut()`/`resetShortcut()` (se guardan en `atajos/<id>`), `conflicts()`, `tooltipFor()`. Una instancia por ventana: `MainWindow::commands()`, rellenada en `MainWindow::registerCommands()`. | Añadir un comando: una línea en `registerCommands()`. Atajos por omisión, grupos. |
| `kit/Fields.h/.cpp` | **Componentes estándar** de ventanas y diálogos: `FieldForm` (filas etiqueta + control, separador, bloque «Más» plegado), `ValueSpin` (número con unidad y valor de referencia: resaltado en el color de acento y botón para volver), `IconToggle` (botones de icono exclusivos). | Aspecto: `Theme.cpp` (`etiquetaCampo`, `botonMas`, `conmutadorIcono`, `valorDistinto`). |
| `kit/Ribbon.h/.cpp` | **Cinta de comandos** (rediseño v0.13.1): barra de la aplicación (`appBar()`), fila de pestañas (`addTab`, `tabLead()`, botones `pestanaCinta`) y una página de grupos por pestaña (`addGroup(pestaña, nombre, comandos grandes, comandos del desplegable)`: botones `cinta_<id>` que usan la acción del registro y el nombre del grupo como menú `nombreGrupo`). La rellena `MainWindow::fillRibbon()`. | Qué comandos van en cada grupo: `fillRibbon()`. Aspecto: `Theme.cpp` (`barraAplicacion`, `filaPestanas`, `filaGrupos`, `botonCinta`, `nombreGrupo`). |
| `kit/ViewBar.h/.cpp` | **Barra de vista estándar** (rediseño v0.13.2): cara superior/inferior/3D (`viewRequested`, `setView`), herramientas de icono (`addTool`), desplegable «⋯» (`moreMenu`) y coordenadas. La usan `MainWindow::buildViewerPane()` (Preparar) y `OperationsPage`. El fondo punteado, la viñeta y el giro entre caras están en `PcbViewer` (`drawGrid`, `drawVignette`, `setViewSide`, `setAnimationsEnabled`). | Botones de la barra; aspecto en `Theme.cpp` (`barraVista`, `botonVista`, `herramientaVista`). Duración del giro en `PcbViewer::setViewSide`. |
| `HomePage.h/.cpp` · `kit/ShortcutsDialog.h/.cpp` · `services/RecentProjects.h/.cpp` | **Página de inicio** (rediseño v0.14.0): lateral, buscador, creación rápida (`createRequested("gerber"/"zip"/"gcode"/"vacio")`) y tarjetas de recientes (`openRequested`); `MainWindow::showHome()`/`showWork()`/`createFromHome()`. **Atajos de teclado** reasignables sobre `CommandRegistry`. **Proyectos recientes**: lista en `proyectos/recientes` y miniaturas en `miniaturas/` (carpeta de datos). | Tarjetas de «NUEVO» (`HomePage` constructor), cuántos recientes (`recent::kMax`); aspecto en `Theme.cpp` (`paginaInicio`, `tarjetaRapida`, `tarjetaReciente`). |
| `kit/ErrorReportDialog.h/.cpp` · `services/UsageLog` (reportes) | **Reportar error** (rediseño v0.14.2): `MainWindow::reportError()` toma hora, último evento (`UsageLog::sequence()`), página y captura al pulsar; el diálogo pide la descripción. `UsageLog::addErrorReport()` guarda en `reportes_error.jsonl` y `reportes/<id>.png`; `errorReports()` y `eventsBefore()` los leen; `summaryMarkdown()` añade «Reportes de error» con la tabla de lo que se hizo antes. | Cuántos eventos previos (`eventsBefore`, `count`); botón `reportarError` de la barra de estado. |
| `kit/NavigatorPanel.h/.cpp` · pestañas de proyectos (`MainWindow`) | **Navegador flotante** (rediseño v0.14.3): árbol del proyecto sobre el visor (`sectionRequested`, `operationRequested`, `item(clave)`); lo crea `MainWindow` sobre Preparar (`navPrep_`) y Operaciones (`navOps_`). **Pestañas de proyectos**: `docTabs_`, `docs_` (`ProjectDocument`), `switchDocument`/`addDocument`/`closeDocument`, `refreshDocumentTabs()`. | Filas del árbol en `NavigatorPanel::rebuild()`; ancho en `place()`; aspecto en `Theme.cpp` (`navegador`, `arbolNavegador`, `pestanasDocumentos`). |
| `MessagesPanel.h/.cpp` | Historial de mensajes (Ver → Historial de mensajes). | Columnas o filtro del historial. |
| `SafetyDialogs.h/.cpp` | Ventanas de seguridad: `SafetyChecklistDialog` (lista de comprobaciones antes de enviar) y otras confirmaciones modales. `popup::setAutomaticAnswers` para pruebas. | **Textos de la lista de seguridad** y avisos obligatorios. |

### 5.2 Pestaña **Preparar**

| Archivo | Qué hace |
|---|---|
| `PcbViewer.h/.cpp` | **Visor 2D** de capas y trayectorias (también en Operaciones): zoom, desplazamiento, medir (`M`), ajustar (`F`), rejilla, área de la máquina, material. Dibujo por mosaicos con `ViewerTiles`. `drawOverlay`, `drawGrid`, `drawStock`, `drawMeasurement`. Modo estándar: `paintStandardPrograms()` (imagen en caché con margen `kStdMargin`, franja al instante, cancelación de dibujos viejos; diagnóstico en `standardDragStats()`). Corte por secciones: `setStandardMoveStates()` (colores por estado, `kStdKinds` y los lápices de `drawStandardPaths()`), `drawSections()`, arrastrar secciones y fiduciales (`mousePressEvent`/`mouseMoveEvent`/`mouseReleaseEvent`, `dragPlan_`), `setPlacingFiducials()`; señales `sectionClicked`, `placingFinished`. |
| `ViewerTiles.h/.cpp` | Motor de dibujo por mosaicos de 256 px en varios hilos (rendimiento; ver `docs/RENDIMIENTO.md`). |
| `PcbViewer3D.h/.cpp` | Vista previa 3D de la placa (cámara orbital, sin OpenGL). |
| `ViewCube.h/.cpp` | Cubo de orientación de las vistas 3D (tamaño, transparencia, arrastre). |
| `LayerPanel.h/.cpp` | Lista de capas: visibilidad, función, color, opacidad. |
| `BoardSetupPanel.h/.cpp` | Material: tamaño, espesor, margen, una/dos caras. |
| `ReliefRender.h/.cpp` | **Sólido 3D** de la pieza en Simular: malla del mapa de alturas (≤ 600 vértices por lado) rasterizada por software en franjas paralelas, color de la textura por píxel con perspectiva (en las paredes, degradado según la altura: `wallTop`/`wallDeep`), lo atravesado en el fondo con el color de la mesa (`bedColor`), caras laterales con el perfil del borde (`sideColor`), luz por la normal (Sobel de radio 2) y búfer de profundidad que usa `Render3D` para la herramienta. |
| `MaterialPanel.h/.cpp` | Material base del modo Sender estándar: tipo, tamaño, altura, sondas que admite y validación. |
| `SectionPanel.h/.cpp` | Preparar → **Placa por secciones** (modo estándar): activar (`cortePorSecciones`), tamaño (`anchoSeccion`, `altoSeccion`), fiduciales (`fiducialesSecciones`, `colocarFiduciales`, `sugerirFiduciales`), secciones (`listaSecciones`, `anadirSeccion`, `quitarSeccion`, `repartirSecciones`, `xSeccion`/`ySeccion`), resumen y avisos (`resumenSecciones`, `avisosSecciones`), `olvidarHechas`. El reparto lo calcula `MainWindow::refreshSections()` con `services/GcodeExport.cpp` → `sectionsView()`. |
| `GcodeJobPanel.h/.cpp` | Preparar → Programa G-code (modo estándar): grupos de colocación (columna «Grupo», menú `menuGrupo`, `editingGroup()`, `colocacionSoloPrograma`; datos `GcodeSource::group` / `groupTransform`, `ProjectModel::placementGroups()`, `setProgramGroup()`, `renamePlacementGroup()`, `setPlacement()`; composición G∘A en `buildStandardJob()`), colocación de cada programa (`placementTarget()`, «Aplicar a todos» `colocacionTodos`, `commitTransforms()` → `MainWindow::applyProgramTransforms()`, que empareja lo hecho; datos `GcodeSource::transform`, `ProjectModel::programTransform()` / `setProgramTransforms()`, pivote `JobTransform::Pivot::GroupCenter`, proyectos antiguos con `applyLegacyTransform()`; Mayús + arrastrar en el visor: `PcbViewer::programDragged`), archivos, orden, «Recargar» (botón `recargarGcode` y menú contextual → señal `reloadRequested`; lo hace `MainWindow::reloadGcode()` / `reloadGcodeInteractive()` con `ProjectModel::replaceGcodeProgram()` y `calib::remapDone()`/`pieceGeometry()` de Sections.h), **colocación en el material** (desplazar, girar, espejo, escala, centrar, a X0 Y0), resumen, avisos por línea y si se puede enviar. |
| `DesignTransformPanel.h/.cpp` | Rotar/desplazar el diseño sobre el material. |
| `CenterFrameTool.h/.cpp` | Herramienta para centrar el diseño en el material. |

La página se arma en `MainWindow::buildPreparePage`.

### 5.3 Pestaña **Operaciones**

| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `OperationsPage.h/.cpp` | Secuencia de fabricación (árbol), añadir/mover/duplicar operaciones, generar en segundo plano (`generate`, `generateAll`, `processQueue`), asistente rápido (`buildQuickAssistant`, `createQuickSequence`), resumen, exportar y simular. | Qué operaciones crea el asistente rápido; columnas del árbol. |
| `OperationEditor.h/.cpp` | Panel de parámetros de la operación seleccionada, por secciones plegables (`addSection`, `addRow`, `populate`, `collect`). Avances, husillo, paso, profundidad y solapamiento son de cada operación (`loadToolFields`, `collectToolFields`): se marcan en naranja si difieren de la herramienta guardada (`savedTool`, `markDifferent`). Incluye el `FiducialEditor` en la sección «Fiduciales». | **Añadir, quitar o reordenar campos** de una operación (en `populate` crear el campo y en `collect` leerlo a `OperationSpec`). |
| `FiducialEditor.h/.cpp` | Tipo, diámetro, cantidad y posiciones de los fiduciales. | — |
| `ToolLibraryDialog.h/.cpp` | Biblioteca de herramientas (crear, editar, borrar). | Campos de cada herramienta. |
| `GcodeExportDialog.h/.cpp` | Exportar G-code: comprobación previa, lista de archivos, vista del texto, guardar como carpeta o ZIP. | — |

### 5.4 Pestaña **Simular**

| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `SimulationPage.h/.cpp` | Controles: reproducir/pausa, velocidad, línea de tiempo, lista de archivos, texto del G-code con la línea en curso, ensayo con la máquina simulada. `tick` avanza la reproducción; `onFileFinished` pasa solo al siguiente archivo (sin ventanas). | Velocidades de reproducción; diseño de la barra de controles. |
| `SimulationView.h/.cpp` | **Vista de la simulación** (planta y 3D; el sólido se dibuja con la cámara por encima del fondo de la pieza; `setSimpleStock`: solo un prisma translúcido, `drawSimpleStock`, lo usa Dispositivo): placa con FR-4 y cobre, arranque de material (`advanceMaterial`, `cellColor`), detalle al acercarse, líneas de trayectoria (`drawLines`), herramienta 3D (`drawTool3D`), seguir herramienta, también usada **en vivo** en Dispositivo (`setLive`, `setLivePosition`). | **Colores de la placa y del cobre simulado** (`cellColor`, `fillHeightTexture`; la máscara aparece desde el primer archivo de láser: `setJob`), grosor/colores de líneas, cubo, cámara. |
| `Render3D.h/.cpp` | Rasterizador por software de la herramienta con búfer de profundidad. | Forma o transparencia de la herramienta dibujada. |

### 5.5 Pestaña **Dispositivo** (Control CNC)

| Archivo | Qué hace | Tocar para… |
|---|---|---|
| `CncPage.h/.cpp` | **Toda la pestaña Dispositivo.** Corte por secciones: `loadSectionJob(k)` (programa de la sección con `calib::sectionProgram` y el ajuste de sus fiduciales), `loadFiducialDrillJob()`, `markSectionProgress()` (al terminar cada archivo o al detenerse: trozos hechos, `sectionLineMaps_`). Las dos cargas borran `projectJob_`: si no, `openSendDialog()` («Enviar…») volvería a generar el trabajo del proyecto encima. El constructor está dividido por comentarios: `// --- Izquierda: visualizador y programa`, `// --- Derecha: estado, control y pestañas`, `// --- Conexiones`. Funciones: `buildMachines` (lista de máquinas/puertos), `connectMachine`/`disconnectMachine`/`useSimulatedMachine`, envío (`loadFiles`, `startJob`, `pauseOrResume`, `stopJob`, `onFileFinished`), mover (`applyJog`, `stepValue`, teclado: `handleJogKey`, `setKeyboardJog`), ceros (`setWorkZero`), `homeMachine` ($H), husillo (`toggleSpindle`, `refreshSpindleButton`), avance manual (`refreshManualLimits`), consola (`appendConsole`, `sendConsole`), correcciones (`buildCorrections`, `refreshCorrections`), reparto del espacio (`resizeEvent`). | Ver §9: pasos de movimiento (`pasoMover`), avance manual por defecto (`avanceManual`, 1000), velocidades de ensayo (`velocidadEnvio`), proporciones de los paneles (`resizeEvent`), botones de cero. |
| (pausa entre archivos) | `CncPage::onFileFinished` → `continuePending()`: volteo y cambio de herramienta; si la ventana se cierra, el archivo queda en `pendingFile_` y «Enviar…» pasa a «Reanudar (archivo N)» (`resumePending`). El trabajo del proyecto se vuelve a generar antes de seguir (con el mapa o la alineación medidos en la pausa). Las teclas de movimiento funcionan en las ventanas con la propiedad `tecladoMovimiento` (`handleJogKey`). | Qué se hace entre archivos; cuándo se regenera el trabajo. |
| `CalibrationPage.h/.cpp` | Subpestaña **Calibración**: pestaña **Secciones** del corte por secciones (`measureFirstEdges` —bordes inferior e izquierdo con `EdgeSettings::bottomLeft`, tramo y puntos de cada cara con `firstEdgeSettings()`, campos `bordeInfDesde/Hasta/Puntos` y `bordeIzqDesde/Hasta/Puntos`, vista previa `previewFirstEdges()` (`PreviewKind::FirstEdges`, tramo dibujado en `paintOverlay`), guardado en `SectionPlan::firstBottom`, `firstLeft`, `firstEdgeSelection`—, `measureSectionFiducials(k, fromFiducial)` —con `fromFiducial` 0–2, desde la posición actual sobre ese fiducial; −1, automático—, `predictedSectionFiducial` (dibujado en `paintOverlay`), taladrar sin medir bordes (casilla `taladrarSinBordes`: `drillWithoutEdges()`; al terminar, `fiducialsDrilled()` guía a la sección 1; en Dispositivo, `CncPage::loadFiducialDrillJob` con la colocación nominal y `loadSectionJob` con la confirmación expresa; dato `SectionPlan::fiducialsDrilledNominal`), desfase sonda↔fresa (`ProbeConfig::offsetX/offsetY/offsetDate` en el perfil; `probeOffset()`, `saveProbeOffset()` con `setMachineSaver()` desde MainWindow, calibración en `finishSectionFit()` con `pendingProbeCal_` de `fiducialsDrilled()`, etiqueta `desfaseSonda`; repetibilidad `probeRepeatability()` / botón `repetibilidadSonda`; simulador `VirtualCnc::setProbeOffset()`), ensayo con la simulada (`ensureShopMode()`, `setRehearsalOnSimulator()`, etiqueta `estadoEnsayo`; modelo `ProjectModel::beginRehearsal()` / `endRehearsal()` / `persistentCalibration()` con `calib::SectionShopState`, `extractShopState()` y `applyShopState()`; `saveProject` guarda `persistentCalibration()`), «Olvidar ▾» (`menuOlvidar`, `forgetCutHere()`, `forgetMeasurementsHere()`; núcleo `calib::forgetCut()` / `forgetMeasurements()`), asignar la última medición a otra sección (`assignLastMeasurement`, `undoAssignMeasurement`, `confirmReplaceAlignment`; botones `asignarMedicion`, `deshacerAsignacion`; núcleo `calib::assignLastMeasurement` en Sections.h; datos `SectionPlan::lastFitSection`, `lastFiducials`, `lastFitPrevious`), superficie medida al empezar cada rutina (`noteSurface`, `liftAboveSurface`, `surfaceWorkZ`; campo `busquedaSuperficie` → `RoutineContext::surfaceSearch`, etiqueta `superficieMedida`), «Desactivar los que no están sobre el G-code» (`deactivatePointsOffCode`, `cutSegmentsOfSide`, campo `margenSobreGcode`; núcleo `calib::keepPointsNearCuts`), alinear sin medir (`useFirstEdgesAlignment`, `reuseLastAlignment`, comunes en `applyStoredAlignment` con la comprobación del cero XY; botones `usarBordes1a`, `reutilizarAlineacion`; datos `Section::fitSource`, `wcoX/Y`, `SectionPlan::firstWco*`, `lastFit`, `lastFitSource`, `lastWco*`), medición guiada (`startGuidedFiducials`, `confirmGuidedFiducial`, `cancelGuidedFiducials`, `guideAdvance`, recuadro `guiaFiducial` con `confirmarFiducial` y `cancelarGuia`; comunes `measureOneSectionFiducial`, `finishSectionFit`), herramienta del taladrado (`drillOptions()`, `updateDrillInfo()`, campos `herramientaTaladro`, `diametroHerramientaTaladro`, `pasoHelice`, `avanceHelice`, `infoTaladrado`), `goToSectionFiducial`, `placeSimulatedSection` (solo en automático), `refreshSectionsTab`; botones `medirBordesSecciones`, `taladrarFiduciales`, `fiducialDesdeAqui` + `medirDesdeAqui`, `irFiducialPrevisto`, `medirFiducialesSeccion` (automático), `radioBusquedaSecciones`, `cortarSeccion`, señales `drillFiducialsRequested` y `cutSectionRequested`); vista previa de los puntos antes de medir (`previewHeightMap`, `previewEdges`, `previewClick` —lo llama el visualizador con `SimulationView::setClickHandler`—, `setPreviewPointActive`, `deactivatePointsInCuts`, `sendPreview`; panel `vistaPreviaPuntos` con `puntosActivos`, `motivoPuntos`, `enviarPuntos`; dibujo al final de `paintOverlay`); mapa de alturas (rejilla, punto de referencia: `setReferenceHere`, `setReferenceCenter`), fiduciales (`goToFiducial`, `assignFiducial`, `probeFiducial`), bordes (`measureEdges`, con `edgeRetreatNeeded()` y el aviso de la distancia de salida; campos `retiradaCanto`, `giroMaximoBordes`), selección de sonda (`selectProbe`, `syncProbes`), dibujo sobre el visor (`paintOverlay`, también el rastro y los puntos de la última rutina: `probeTrace()`, colores en `paintOverlay`), registro en vivo (`registroRutina`, `appendRoutineLog`), `beginTrace()`/`endTrace()` y la señal `failureAt` (Dispositivo centra la vista con `SimulationView::centerOn`). | Tamaño de rejilla por defecto, textos de los pasos, lo que se dibuja sobre la placa, colores de los puntos de sonda. |
| `SendJobDialog.h/.cpp` | Diálogo «Enviar a la CNC»: resumen, correcciones, avisos y comprobaciones. | Textos y comprobaciones previas al envío. |
| `ToolChangeDialog.h/.cpp` | Ventana entre archivos: cambiar herramienta, mover ejes, rehacer cero Z (sonda o papel). Al abrirse va sola al **punto de referencia** (el del mapa de alturas; `goToReference`, botón «Volver al punto de referencia»); casilla «Mover con el teclado». Cerrarla (Esc, «Cerrar y seguir después») no detiene el trabajo: `postponed()`; «Detener el trabajo»: `stopped()`. | Pasos del cambio de herramienta; a qué altura se desplaza al punto de referencia. |
| `FlipDialog.h/.cpp` | Volteo guiado de doble cara con dibujo y comprobación de fiduciales. Con `fresh = false` (al volver a abrirlo) conserva lo medido. Botón «Zona del mapa…» (`CalibrationPage::editHeightMapArea`). | — |
| `GrblSettingsDialog.h/.cpp` | Ajustes `$$` de GRBL: leer, editar con confirmación, comparar con el perfil. | — |
| `JogKeysDialog.h/.cpp` | Configurar las teclas de mover. | — |
| `MachineProfileDialog.h/.cpp` | Crear/editar/duplicar/borrar perfiles de máquina y sus sondas. | Campos del perfil que se pueden editar. |

---

## 6. `tests/` — pruebas automáticas (doctest)

| Archivo | Prueba |
|---|---|
| `test_main.cpp` | Punto de entrada de doctest. |
| `test_geometry.cpp`, `test_gerber.cpp`, `test_excellon.cpp`, `test_classifier.cpp` | Geometría, intérpretes y clasificador. |
| `test_tools_board.cpp`, `test_machine.cpp` | Herramientas, placa, perfiles. |
| `test_cam.cpp`, `test_post.cpp` | Operaciones y G-code generado. |
| `test_sim.cpp`, `test_calib.cpp`, `test_doubleside.cpp` | Simulación, calibración, doble cara. |
| `test_sections.cpp` | Corte por secciones: trayectorias, reparto, comprobaciones y la placa simulada en 4 secciones. |
| `test_grbl.cpp`, `test_grbl_link.cpp` | Protocolo, emulador y enlace serie. |
| `test_app_services.cpp` | Proyecto, guardar/abrir, importar, exportar, deshacer. |
| `test_ui.cpp` | Interfaz (sin pantalla, `QT_QPA_PLATFORM=offscreen`): cada versión tiene su caso (`"0.9.5: …"`). Buscan los controles por su **`objectName`**: si renombras uno, actualiza la prueba. |

Ejecutar: en Qt Creator, *Herramientas → Pruebas*, o `ctest` en la carpeta de compilación.

---

## 7. `external/` — terceros (no se modifican)

| Carpeta | Para qué |
|---|---|
| `clipper2/` | Operaciones booleanas y desplazamientos de polígonos (aislamiento, vaciado). |
| `doctest/` | Marco de pruebas. |
| `miniz/` | Leer y escribir ZIP (`.adza`, importación de ZIP, exportación). |

---

## 8. `docs/`

| Archivo | Contenido |
|---|---|
| `MAPA_DEL_CODIGO.md` | Este documento. |
| `ETAPA_0_B_C.md` | Base: importación Gerber/Excellon, geometría, clasificador. |
| `ETAPA_D1.md` | Placa, herramientas, vistas, proyecto. |
| `ETAPA_D2.md` | Operaciones de manufactura y transformaciones del diseño. |
| `ETAPA_E.md` | Pausas, G-code GRBL y simulación. |
| `ETAPA_F.md` | Calibración (mapa de alturas, fiduciales, bordes). |
| `ETAPA_G.md` | Conexión con GRBL por puerto serie. |
| `ETAPA_H.md` | Doble cara y volteo guiado. |
| `INTERFAZ.md` | Criterios de diseño de la interfaz y colores. |
| `RENDIMIENTO.md` | Cómo se optimizaron los visores y la simulación. |

---

## 9. ¿Dónde cambio…? (recetas)

| Quiero cambiar… | Archivo → lugar |
|---|---|
| Colores de botones, paneles, bordes, letras (claro u oscuro) | `ui/Theme.cpp` → `light()` / `dark()` (tokens) y `styleSheet()` (selectores QSS). |
| Color de fondo de los visores | `ui/Theme.cpp` → token `viewport` en `light()`/`dark()`. |
| Color por defecto de cada capa o de cada operación | `services/ProjectModel.cpp` → `defaultColor()` y el `switch` de colores de operación. |
| Duración, ancho, colores o posición de las notificaciones | `ui/Notifications.cpp` → constructor de `Notification` (`lifeMs_`), `severityColor()`, `NotificationCenter::place()`; `ui/Notifications.h` → `kWidth`, `kMax`. |
| Botón de notificaciones de la barra de estado | `ui/MainWindow.cpp` → constructor, bloque `// Botón para mostrar u ocultar las notificaciones`. |
| Menús y atajos de teclado | `ui/MainWindow.cpp` → `buildMenus()`; vistas (`Alt+1/2/3`, `F`, `M`) en `buildViewerPane()`. |
| Nombre u orden de las pestañas superiores | `ui/MainWindow.cpp` → `buildTopBar()` (`titles`) y `showTab()`. |
| Pasos de la lista «Paso» de Mover | `ui/CncPage.cpp` → donde se crea `pasoMover`: `{"0.01", "0.05", …, "50"}` y el paso inicial (`findData(1.0)`). |
| Avance manual por defecto (1000 mm/min) | `ui/CncPage.cpp` → donde se crea `avanceManual` (`setValue(1000)`). |
| RPM del husillo y su confirmación | `ui/CncPage.cpp` → `rpmHusillo`, `toggleSpindle()`, `refreshSpindleButton()`. |
| Botones de Mover (tamaño, disposición, casas *home*/*work*) | `ui/Controls.cpp` → `JogPad` (constructor); estilo en `ui/Theme.cpp` → `QPushButton[jog="true"]`. |
| Botones de cero (X, Y, XY, Z, Z-probe) | `ui/CncPage.cpp` → fila `ceroX`… `ceroZSonda`; acción en `setWorkZero()`; sonda en `CalibrationPage::zeroZWithContinuity()`. |
| Proporciones de los paneles de Dispositivo | `ui/CncPage.cpp` → `resizeEvent()` (máquinas 230 px, derecha 36 %, arriba ≤ 45 %). |
| Velocidades del ensayo simulado (×1…×1000) | `ui/CncPage.cpp` → `velocidadEnvio` (lo usan el envío, `JobSender::setSpeed`, y la máquina simulada en la calibración, `SimulatedMachineLink::setTimeFactor`). |
| Teclas de mover por defecto | `services/JogController.h` → `struct JogKeys` (`keys`, `feedXY`, `feedZ`). |
| Textos de la lista de seguridad | `ui/SafetyDialogs.cpp` (y `ui/SendJobDialog.cpp` para el primer envío). |
| Mensajes de error/alarma de GRBL | `core/grbl/GrblProtocol.cpp` → `errorText()`, `alarmText()`. |
| Perfil de fábrica de la máquina | `core/machine/MachineProfile.cpp` → `genmitsu3020ProMaxV2()`. |
| Sondas por defecto | `core/machine/MachineProfile.cpp` → `defaultContinuityProbe()`, `default3DProbe()`. |
| Herramientas por defecto | `core/tools/Tool.cpp` → `defaultToolLibrary()`. |
| Parámetros por defecto de una operación | `core/cam/Operations.cpp` → `defaultSpec()`. |
| Cómo se calcula el aislamiento / vaciado / taladrado / contorno / láser | `core/cam/Operations.cpp` → la clase `…Generator` correspondiente, método `generate`. «Evitar pasadas innecesarias» (`OperationSpec::skipCleared`): `clearedByPrior()` calcula lo ya despejado con `CamContext::prior` (las operaciones anteriores y su resultado); el aislamiento recorta sus contornos (`keepRegionFor()`, `keepPieces()`) y el vaciado convierte lo que falta en zonas nuevas que vacía enteras (`work` en `ClearingGenerator`). El vaciado y el láser ordenan por zonas (islas): ver los comentarios «Orden:» en `ClearingGenerator` (árbol de anillos recorrido en profundidad) y `LaserGenerator` (contorno y relleno por isla). |
| Texto del G-code (cabecera, comentarios, M3/M5, alturas) | `core/cam/GrblPost.cpp` → `postProcessGrbl()` y `PostOptions` en `GrblPost.h`. |
| Campos del panel de una operación | `ui/OperationEditor.cpp` → `populate()` y `collect()` (leer); los avances y el husillo, en `loadToolFields()` / `collectToolFields()`. |
| Color de los valores distintos a la herramienta | `ui/Theme.cpp` → `QDoubleSpinBox[valorDistinto="true"]`. |
| Bajada máxima para buscar la superficie al empezar una medición | `ui/CalibrationPage.cpp` → `surfSearch_` (`busquedaSuperficie`); `core/calib/ProbeRoutines.cpp` → `Prober::findSurfaceHere`. |
| Margen de «Desactivar los que no están sobre el G-code» | `ui/CalibrationPage.cpp` → `nearMargin_` (`margenSobreGcode`, 0 = un espaciado); `core/calib/Calibration.cpp` → `keepPointsNearCuts`. |
| Subida antes de la medición precisa (mapa de alturas) | `ui/CalibrationPage.cpp` → `hRetract_` («Subida antes de medir con precisión»); `core/calib/ProbeRoutines.cpp` → `probeHeightMap` y `Prober::setRetract`. |
| Corte por secciones en Dispositivo (bordes de la primera colocación, profundidad del taladrado, aviso del residuo, medir desde un fiducial, comprobación del recorrido, qué se marca hecho) | `ui/CalibrationPage.cpp` → `measureFirstEdges()` (lo que alcanza la máquina: recorrido − 10 mm), `measureSectionFiducials()` (umbral de 0,05 mm del residuo, 4 mm para partir de la posición actual en automático, orden de medida desde el fiducial elegido), `placeSimulatedSection()` (colocación simulada, cero de trabajo centrado en el recorrido); `ui/CncPage.cpp` → `loadFiducialDrillJob()` (profundidad, avance de bajada, S), `loadSectionJob()` (bloque «¿Cabe en el recorrido real?»: espacio de máquina positivo o negativo según la posición actual; sin búsqueda de origen solo se avisa), `markSectionProgress()`. |
| Cómo se parte una trayectoria entre secciones (borde, preferencia de sección, entrada, traslape) | `core/calib/Sections.cpp` → `splitTrajectory()` (insets con el radio, «sigue en la misma mientras pueda», cerca de un fiducial solo la última, traslape hacia atrás) y el bloque `if (!pc.whole)` de `sectionProgram()` (Z 0,5 y avance de entrada); campo `traslapeSecciones` en `ui/SectionPanel.cpp`. |
| Corte por secciones en Preparar (colores, tamaño por defecto, reparto de la placa, fiduciales sugeridos) | `ui/PcbViewer.cpp` → lápices al principio de `drawStandardPaths()` (hecho, sin sección, elegida, apartada) y `drawSections()`; `ui/SectionPanel.cpp` → `setEnabledPlan()` (recorrido − 20 mm), `tileSections()`, `suggestFiducials()`; `services/GcodeExport.cpp` → `sectionsView()` (estados por movimiento). |
| Puntos de calibración activables (vista previa, colores, reglas, margen de los cortes) | `ui/CalibrationPage.cpp` → `startPreview()`, `updatePreviewPanel()`, `previewClick()` (radio de elección `kPickPx`), `deactivatePointsInCuts()` (radio de la herramienta + el de la sonda), colores al final de `paintOverlay()`; reglas en `core/calib/Calibration.cpp` → `heightSelectionProblem()`, `edgeSelectionProblem()`; guardado en `services/ProjectFile.cpp` (`heightSelection`, `edgeSelection`, `heightMap.active`). |
| Búsqueda de bordes: retirada del canto, distancias y subida | `ui/CalibrationPage.cpp` → controles de la pestaña Bordes (`eRetreat_`, `eRetract_`, `eInset_`…); `core/calib/ProbeRoutines.cpp` → `probeEdges`, lambda `edgePoint`. |
| Reconocer otras extensiones o nombres de capas | `core/layers/LayerClassifier.cpp` → tabla de extensiones y `classify()`. |
| Rejilla y referencia del mapa de alturas | `ui/CalibrationPage.cpp` (`setReferenceHere`, `setReferenceCenter`) y `core/calib/ProbeRoutines.cpp` (`probeHeightMap`). |
| Extender el mapa de alturas (límite, ajuste, transición, rayado, aviso) | `core/calib/Calibration.cpp` → `HeightGrid::maxExtension()`, `surfaceFit()`, `interpolate()`, `extrapolatedZone()`, aviso en `correctionNotices()`; `ui/CalibrationPage.cpp` → campo `extenderMapa` (`hExtend_`, `updateExtendInfo()`), rayado en `paintOverlay()` («Zona extrapolada»); `services/GcodeExport.cpp` → `jobAreas()` (puntos de corte); guardado en `ProjectFile.cpp` y `HeightMapHistory.cpp` (`extend`). |
| Zona del mapa de alturas (centro y tamaño, desfase, «Ajustar a espacio PCB») | `ui/CalibrationPage.cpp` → `heightMapGrid()` / `setHeightMapGrid()` (centro `hcx_`, `hcy_`, tamaño `hw_`, `hh_`), `fitHeightMapToWorkArea(offset)`, `fitHeightMapToPcb()` (toma el G-code del contorneado), `editHeightMapArea()` (ventana desde el volteo). |
| Cara que se calibra | `ui/CalibrationPage.cpp` → `sequenceSide()` (primera de la secuencia), `setSide()` (la llama Dispositivo con la cara del archivo en curso), `followSequence()`. |
| Altura de desplazamiento entre tramos y enlace sin subir | `core/cam/Operation.h` (`travelZ`, `linkPaths`), `core/cam/Operations.cpp` → `generateOperation()` (llama a `linkChains`), `core/cam/GrblPost.cpp` (usa `travelZ`), `ui/OperationEditor.cpp` (sección «Desplazamientos»). |
| Evitar pasadas innecesarias (casilla, contexto y recálculo de las posteriores) | `core/cam/Operation.h` (`skipCleared`, `PriorOperation`, `CamContext::prior`), `core/cam/Operations.cpp` (`clearedByPrior`, `keepPieces`), `ui/OperationsPage.cpp` → `processQueue()` (rellena `prior`), `services/ProjectModel.cpp` → `invalidateDependents()`, `services/ProjectFile.cpp`, `ui/OperationEditor.cpp` (`skipCleared_`). |
| Láser: uso (corrosión / máscara antisoldante) y aberturas | `core/cam/Operation.h` (`LaserPurpose`, `maskExpansion`), `core/cam/Operations.cpp` → `LaserGenerator`, `services/CamContextBuilder.cpp` (capas de máscara → `maskTop`/`maskBottom`), `ui/OperationEditor.cpp` (`laserPurpose_`, `maskExpansion_`). |
| Origen del láser (agujero de referencia y bordes marcados) | `core/cam/Operations.cpp` → `LaserRefHoleGenerator`; `ui/ToolChangeDialog.cpp` → grupo «Alineación del láser» (`assignLaserOrigin`, `markLaserEdgePoint`, `goToNextLaserEdgePoint`); `ui/CncPage.cpp` → `continuePending()` y `laserRefHoleWork()`; `core/calib/Calibration.cpp` → `solveEdges` (bordes que haya); `core/calib/GcodeCorrector.cpp` → `correctionsFor(…, laser)` usa `SideCalibration::laserEdges` en los archivos de láser. |
| Modo láser de GRBL, puntero y husillo en % | `core/machine/MachineProfile.h` (`laserSharesSpindleMax`, `laserPointerS`, `autoLaserMode`, `effectiveLaserMaxS()`), `ui/MachineProfileDialog.cpp`, `ui/CncPage.cpp` → `laserMode()`, `setLaserMode()`, `ensureModeFor()` (lo llaman `beginFile` y `continuePending`), `setLaserPointer()`, `refreshSpindleUi()`, `toggleSpindle()`; `ui/ToolChangeDialog.cpp` → `setLaserPointer`/`setPointer` (se apaga en `done`). |
| Botón para volver al valor de la herramienta | `ui/OperationEditor.cpp` → `withReset()` y `markDifferent()` (propiedad `valorGuardado`). |
| Colores de la placa simulada | `ui/SimulationView.cpp` → `cellColor()`. |
| Modo Sender estándar: color, intensidad y altura del degradado | `ui/Controls.h` → `GradientVeil::color_` (alfa = intensidad), `ui/MainWindow.cpp` → `veil_->setCoverage(1.0 / 6.0)`; duración en `GradientVeil::kShowMs` / `kHideMs`. |
| Qué secciones de Preparar se ven en cada modo de trabajo | `ui/MainWindow.cpp` → `sections_` (campo `modes`) en `buildPreparePage`. |
| Rendimiento con G-code grande | Preparar: `ui/PcbViewer.cpp` → `rebuildStandardPaths()` (niveles de detalle `kStdLodTol` y trozos de ≤ `kStdChunkMm` mm, en un `StdPaths` inmutable), `renderStandardImage()`, `renderStandardCache()` (en el acto solo lo visible) y `paintStandardPrograms()`: la caché cubre la vista y un margen (`PcbViewer::kStdMargin`, 0,5 = 50 % por lado; `standardCacheTransform()`, `stdCacheValid_`); lo que queda fuera se dibuja al instante con `drawStandardPaths(…, fast = true)` y el nivel de `standardLod(scale, 3.0)` (error ≤ 3 px); `requestStandardRender()` cancela el dibujo en curso si ya no sirve (`stdCancel_`) y `standardRenderFinished()` lo coloca; ventana de 300 ms en `lastInteraction_` (la marcan la rueda, el arrastre y `zoomBy()`, que usan el menú Ver y las teclas +/−); Simular recibe los programas ya interpretados (`SimulationPage::loadFiles(files, parsed)`); arranque de material: `core/sim/MaterialSim.cpp` → `HeightMap::cut()` (salta el círculo ya cortado por el tramo anterior con fresa plana); vista 3D: `ui/ReliefRender.cpp` y la caché `reliefKey_` en `ui/SimulationView.cpp`. |
| Material de la vista de Dispositivo (prisma translúcido) | `ui/CncPage.cpp` → `view_->setSimpleStock(true)`; dibujo en `ui/SimulationView.cpp` → `drawSimpleStock()` (alfa de las caras y aristas). |
| Colores del sólido de Simular (mesa, paredes, caras laterales) | `ui/SimulationView.cpp` → `drawBoard()` (parámetros `rp.sideColor`, `rp.wallTop`, `rp.wallDeep`); valores por defecto en `ui/ReliefRender.h` (`bedColor`). |
| Centro de giro de la colocación del G-code | `core/gcode/Transform.h` → `JobTransform::pivot`; `services/GcodeExport.cpp` → `buildStandardJob()`; desplegable `pivoteColocacion` en `ui/GcodeJobPanel.cpp`. |
| Modo estándar: simulación con el material y la herramienta de cada tramo | `core/board/WorkMaterial.cpp` → `materialSurfaceColor()` / `materialDeepColor()`; `SimBoard::customMaterial` y `SimFile::toolsByLine` (de `cam::GcodeFile::toolsByLine`) en `ui/SimulationView.cpp` → `toolForMove()`, `styleFor()`; los rellenan `ui/MainWindow.cpp` (Simular), `ui/CncPage.cpp` → `pushJobToView()` y `services/GcodeExport.cpp` → `buildStandardJob()`. |
| Modo estándar: calibración sobre el material (placa de trabajo, sondas según el material, mapa ajustado al programa) | `services/ProjectModel.cpp` → `workBoard()` (la usan Calibración, Dispositivo, Enviar y los avisos); `ui/CalibrationPage.cpp` → `applyWorkMode()`, `onWorkAreaChanged()`, `syncProbes()` (desactiva la de continuidad si el material no conduce, con `board::probesFor()`), `fitHeightMapToPcb()` (en modo estándar, lo que corta el programa) y `resetSimulatedBoard()`. |
| Modo estándar: de los programas al trabajo (validación, M6, archivos para Simular y Dispositivo) | `services/GcodeExport.cpp` → `buildStandardJob()` (lo usa `buildGcode()` en modo estándar; aplica `ProjectModel::jobTransform()` alrededor del centro de lo que cortan los programas); `ui/MainWindow.cpp` → `refreshStandardJob()`, `importGcode()`; los programas se guardan en `services/ProjectModel` (`gcodePrograms`) y en el `.adza` (`gcode/…`). |
| Redondeo de los botones | `ui/Theme.cpp` → reglas `QPushButton` y `QToolButton` (`border-radius: 0`). |
| Tamaño/transparencia del cubo 3D | `ui/ViewCube.cpp` (opacidad) y `SimulationView::cubeArea()` (tamaño). |
| Rueda del ratón en campos numéricos | `ui/Controls.cpp` → `installWheelGuard()` (clase `WheelGuard`). |
| Versión del programa | `CMakeLists.txt` (raíz) → `project(... VERSION x.y.z ...)`. |

### Añadir una operación nueva (resumen)
1. `core/cam/Operation.h`: nuevo valor en `OperationType` y, si hace falta, campos en
   `OperationSpec`.
2. `core/cam/Operations.cpp`: una clase `MiGenerator : public OperationGenerator`, su
   registro en `operationRegistry()`, su caso en `defaultSpec()`, `operationTypeName()` e
   `isCompatible()`.
3. `services/ProjectModel.cpp`: su color.
4. `ui/OperationEditor.cpp`: sus campos en `populate()`/`collect()`.
5. `ui/OperationsPage.cpp`: el botón o menú para añadirla.
6. `services/ProjectFile.cpp`: si añadiste campos, guardarlos y leerlos.
7. Una prueba en `tests/test_cam.cpp`.

### Añadir un campo nuevo al proyecto
`ProjectModel.h` (dato + señal) → `ProjectModel::snapshot/restore` (deshacer) →
`ProjectFile.cpp` (guardar/abrir) → la pantalla que lo edita.

---

## 10. Datos que el programa guarda fuera del proyecto

| Qué | Dónde (Windows) | Código |
|---|---|---|
| Preferencias (tema, modo experto, panel contraído, teclado activo, teclas, exportación, últimas carpetas usadas, tamaño de la ventana) | Registro: `HKEY_CURRENT_USER\Software\Adza\Adza PCB Studio` (claves `interfaz/tema`, `interfaz/experto`, `teclado/activo`, `exportar/zip`…) | `QSettings` en `Theme.cpp`, `MainWindow.cpp`, `CncPage.cpp`, `JogController.cpp`, `GcodeExportDialog.cpp`, `SimulationPage.cpp` |
| Perfiles de máquina | `%APPDATA%\Adza\Adza PCB Studio\machines\*.json` | `services/MachineProfileStore.cpp` |
| Biblioteca de herramientas | `%APPDATA%\Adza\Adza PCB Studio\tools.json` | `services/ToolLibraryStore.cpp` |
| Historial de mapas de alturas (recuperación) | `%APPDATA%\Adza\Adza PCB Studio\mapas_altura\*.json` | `services/HeightMapHistory.cpp` |
| Registro de uso (monitoreo del flujo de trabajo) | `%APPDATA%\Adza\Adza PCB Studio\registro_uso\sesion_*.jsonl` (activar/desactivar: clave `registroUso/activo`) | `services/UsageLog.cpp`, `ui/UsageMonitor.cpp` |
| Proyectos | Donde los guardes: `.adza` (ZIP con `project.json` + archivos originales) | `services/ProjectFile.cpp` |

El nombre de la organización y de la aplicación (que deciden esas rutas) están en
`src/app/main.cpp` (`setOrganizationName`, `setApplicationName`). Para volver a los
valores de fábrica basta con borrar la clave del registro o esos archivos JSON.

---

## 11. `src/app/main.cpp`

Arranque: nombre y versión de la aplicación, tema guardado, opciones de línea de órdenes
(capturas automáticas `--captura`, `--pestana`, `--tema`, `--demo-operaciones`…, útiles para
pruebas) y **abrir un `.adza` con doble clic** (si el argumento termina en `.adza` o
`.adza.zip`, se abre como proyecto; si no, se importa).
