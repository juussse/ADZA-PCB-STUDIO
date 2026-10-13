# Adza PCB Studio — Auditoría técnica (Etapa A)

Fecha: 12-oct-2026 · Alcance: carpeta `Adza_pcb_studio` completa · **No se modificó código.**

Convención usada en todo el documento:

- **[H] Hecho comprobado**: verificado leyendo el código o los metadatos de compilación.
- **[S] Supuesto / hipótesis**: plausible, no verificado (falta ejecutar o falta información).
- **[R] Recomendación**: propuesta técnica para aprobación.

Método: se leyó íntegramente todo el código propio (11 archivos, ≈1 100 líneas) y el `CMakeLists.txt`, y se revisaron los metadatos de `build/`. No fue posible compilar ni ejecutar en el entorno de auditoría (Qt 6 no disponible), por lo que **ningún comportamiento se verificó mediante ejecución**; los defectos listados se derivan de la lectura del código y se indica cuándo dependen del archivo de entrada.

---

## 1. Resumen de la arquitectura encontrada

### 1.1 Stack tecnológico [H]

| Elemento | Valor |
|---|---|
| Lenguaje | C++17 |
| Framework | Qt 6.11.1, solo módulo **Widgets** (no hay SerialPort, OpenGL, Concurrent ni Test) |
| Compilador / build | MinGW 64-bit, CMake ≥ 3.16, Qt Creator (5 configuraciones en `build/`) |
| Dependencias externas | `miniz` (compilada y usada para leer ZIP). `minizip` está copiada en `external/`, pero **no se compila ni se usa** (además requiere zlib) |
| Control de versiones | **No existe repositorio git** |
| Pruebas | **Ninguna** |
| Estado de compilación | `build/..._Profile/Adza_pcb_studio.exe` tiene fecha del 15-sep-2026 20:03, idéntica a la última edición de `gerberparser.cpp` → el código actual compila [H]. Las otras 4 configuraciones son de julio (obsoletas). |

### 1.2 Archivos y responsabilidades [H]

| Archivo | Líneas aprox. | Responsabilidad real |
|---|---|---|
| `main.cpp` | 13 | Arranque, ventana maximizada |
| `adza_pcb_studio.{h,cpp,ui}` | 230 | Ventana principal: menú (casi todo sin implementar), barra de herramientas, panel lateral intercambiable, importación de ZIP con Gerber |
| `gerber.{h,cpp}` | 135 | Estructuras de datos: `Aperture`, `Region`, `DrawCommand`, `Gerber` (capa) |
| `gerberparser.{h,cpp}` | 390 | Parser RS-274X parcial, línea por línea |
| `pcbviewer.{h,cpp}` | 260 | Visor 2D con `QPainter`: rejilla, desplazamiento (botón central), zoom en el cursor |
| `centerframetool.{h,cpp}` | 215 | Panel "Centrar marco": solo interfaz; los botones imprimen en consola |
| `apertura.{h,cpp}` | 13 | Clase vacía, **no incluida en CMake** (código muerto) |

### 1.3 Diagrama de la arquitectura actual [H]

```mermaid
flowchart LR
    main --> MW[Adza_pcb_studio<br/>QMainWindow]
    MW -->|"Archivo › Abrir Gerber"| ZIP[miniz<br/>lectura ZIP]
    ZIP -->|"solo *.gbr"| GP[GerberParser]
    GP --> G[(Gerber<br/>aperturas, Dcomandos, regiones)]
    MW -->|"gerberList (público)"| V[PCBViewer<br/>QPainter]
    G --> V
    MW -->|"botón Centrar Marco"| CFT[CenterFrameTool<br/>solo UI]
```

Observaciones de acoplamiento [H]:
- La ventana principal escribe directamente en `viewer->gerberList` (miembro público) y asigna colores según el nombre de la capa: el modelo, la vista y la lógica de importación están mezclados.
- El parser **invierte el eje Y** al leer coordenadas (`y = -...`), es decir, introduce una convención de pantalla dentro del modelo geométrico. Para CAM y para el volteo de doble cara esto es peligroso: la geometría almacenada ya no está en las coordenadas del archivo.
- No hay modelo de proyecto, ni de placa/material, ni de máquina.

---

## 2. Inventario de funcionalidades

### 2.1 Estado real de lo existente

| Funcionalidad | Estado | Evidencia / comentario |
|---|---|---|
| Abrir ZIP de Gerber | **Parcial** [H] | Solo procesa entradas que terminan exactamente en `.gbr` (sensible a mayúsculas). Ignora `.GTL/.GBL/.GKO/.GTS/.cmp/.sol/.drl/.xln`, etc., habituales en Eagle, Proteus o Altium. No permite abrir archivos sueltos. |
| Abrir Excellon | **No implementado** [H] | Acción de menú sin slot |
| Proyecto (abrir/guardar/recientes) | **No implementado** [H] | Acciones sin slot; botón "Guardar" sin conectar |
| Parser Gerber — `%MO` unidades | **Parcial** [H] | Se lee, pero **nunca se aplica**: un archivo en pulgadas se dibuja 25,4 veces más pequeño |
| Parser — `%FS` formato | **Parcial** [H] | Lee dígitos enteros/decimales. Ignora la supresión de ceros (`L`/`T`): con `%FSTAX` las coordenadas serán erróneas |
| Parser — `%ADD` aperturas | **Parcial** [H] | Círculo y rectángulo simples, y polígono. **Círculo o rectángulo con agujero → diámetro 0** (`toFloat("0.8X0.4")` falla). Obround sin dimensiones. Macros (`%AM`) **no se interpretan** (KiCad 7+ usa la macro `RoundRect` en muchos pads) |
| Parser — `%LP` polaridad | **Incorrecto** [H] | Une todas las regiones oscuras y al final resta todas las claras, sin respetar el orden. En Gerber, una región clara solo borra lo dibujado **antes** que ella |
| Parser — `%IN` nombre de capa | Funciona [H] | Es un atributo obsoleto; KiCad y otros usan `%TF.FileFunction` (X2), que se ignora |
| Parser — regiones G36/G37 | **Parcial** [H] | Solo segmentos rectos. Cualquier línea `G..` dentro de una región (p. ej. `G01*`, `G03*`, comentarios `G04`) **desactiva el modo región**, y las coordenadas siguientes se interpretan como trazos [H por código; el impacto depende del generador, S] |
| Parser — trazos D01 / destellos D03 | **Se leen pero no se dibujan** [H] | `renderGerber` solo rellena `regionCompleta`; el código de pistas y pads está comentado. **Las pistas y los pads no aparecen en pantalla**, solo los rellenos (G36/G37) |
| Parser — arcos G02/G03, G74/G75, I/J | **No implementado** [H] | Las líneas `G0nX..Y..I..J..` se descartan; una línea `X..Y..I..J..D01*` produce una coordenada Y inválida |
| Parser — coordenadas modales | **Defecto grave** [H] | Gerber permite omitir X o Y si no cambian. `parseX` accede a `coordenadas[1]` sin comprobar: con `X1000D01*` → aserción en Debug / comportamiento indefinido en Release. Las líneas que empiezan por `Y` se ignoran por completo |
| Parser — coordenadas negativas pequeñas | **Defecto** [H] | El relleno con ceros se antepone **delante del signo** (`-500` → `000-500`), lo que produce un valor incorrecto |
| Parser — líneas combinadas | **No soportado** [H] | `G01X..Y..D01*` y `G54D10*` se descartan (la selección de apertura se pierde) |
| Parser — `M02` (`parseM`) | **Código defectuoso** [H] | Un bucle de 360 iteraciones con `qDebug()` por cada comando D01 que no produce ningún resultado: no aporta nada y ralentiza mucho los archivos grandes |
| Robustez de importación ZIP | **Defecto** [H] | Si falla `mz_zip_reader_file_stat`, se cierra el ZIP y el bucle **continúa** usando el lector cerrado (comportamiento indefinido) |
| Identificación de capas | **Mínima** [H] | Por subcadenas del `%IN` ("top copper", "soldermask"…), con una rama duplicada. Sin asignación manual |
| Visor: desplazamiento y zoom | Funciona [H] | Zoom centrado en el cursor; rejilla de 10 mm. `resizeEvent` **reinicia la posición de vista** en cada redimensionado |
| Visor: capas, visibilidad, selección, medición, ajuste a pantalla | **No implementado** [H] | `visible` existe, pero no hay interfaz para cambiarlo |
| Visor: rendimiento | **Limitado** [H] | `united()` de `QPainterPath` región por región (coste cuadrático en planos de cobre grandes); `for (Gerber g : gerberList)` copia cada capa en cada repintado |
| Menús Edit/Ver/Ayuda (Panelizar, Alinear, Exponer, vistas 3D, grilla) | **No implementado** [H] | Acciones sin slot |
| Herramienta "Centrar marco" | **Solo UI** [H] | Campos de cara superior/inferior/izquierda/derecha y tamaño estimado; `Medir/Centrar/Reiniciar` solo imprimen texto. Es la semilla del método de registro por bordes |

### 2.2 Funcionalidades requeridas e inexistentes [H]

Excellon · contornos y geometría auxiliar · lectura y visualización de G-code · modelo de material, contorno, área de mecanizado y WCS · biblioteca de herramientas · todas las operaciones CAM (aislamiento, vaciado, perforación, contorneado, pestañas) · motor de desplazamiento geométrico (offset) · postprocesadores · validación de límites con la envolvente de la herramienta · simulación previa y en ejecución · comunicación serie y controlador ficticio · sondeo · registro y fiduciales · mapa de alturas · flujo de doble cara · sistema de seguridad · persistencia de proyecto · registro de eventos · pruebas automatizadas · control de versiones.

**Conclusión del inventario:** el proyecto es un prototipo temprano de **visor Gerber (≈10–15 % del objetivo)**. Ninguna funcionalidad CAM, CNC ni de calibración existe todavía.

---

## 3. Módulos reutilizables

| Componente | Decisión | Justificación |
|---|---|---|
| Stack Qt 6 Widgets + CMake + MinGW | **Conservar** [R] | Adecuado para una aplicación de escritorio industrial; Qt aporta `QSerialPort`, `QtConcurrent`, `QtTest` y `QOpenGLWidget`/RHI si se necesita más rendimiento |
| Lectura de ZIP con `miniz` | **Conservar y encapsular** | Funciona; se moverá a un `ArchiveReader` dentro del módulo de importación |
| `minizip`, `apertura.*` | **Eliminar** (con aprobación) | Código muerto; `minizip` añade una dependencia de zlib innecesaria |
| `PCBViewer` (navegación pan/zoom) | **Adaptar** | Conservar la lógica de zoom en el cursor y la rejilla; mover la inversión de Y a la transformación de vista; añadir caché de trayectos por capa, capas, selección y medición. Valorar `QGraphicsView` o una escena propia con *tiles* si el rendimiento no basta [S] |
| Estructuras `Aperture`/`Gerber` | **Sustituir** | Mezclan estado del parser (posición actual, apertura actual) con el modelo y almacenan Y invertida |
| `GerberParser` | **Reescribir** | El enfoque línea a línea es incompatible con la especificación (los comandos se separan por `*`, no por líneas). Se reaprovechan las ideas: tabla de comandos y conversión de formato |
| `CenterFrameTool` | **Adaptar** | Su interfaz encaja con la pestaña Calibración / registro por bordes; hay que conectarla al modelo de medición y al controlador |
| Ventana principal | **Reestructurar** | Pasar al esquema de pestañas (Proyecto, Previsualización, Operaciones, Calibración, Simulación, Control CNC) con paneles acoplables |

Bibliotecas externas recomendadas [R]:

| Biblioteca | Uso | Licencia |
|---|---|---|
| **Clipper2** | Uniones, diferencias y desplazamientos (offset) de polígonos en coordenadas enteras: base del aislamiento, el vaciado y la compensación de herramienta | Boost (permisiva) |
| Eigen (opcional) | Mínimos cuadrados y SVD para registro y ajuste de círculos/rectas (también puede hacerse a mano en 2D) | MPL2 |
| Qt SerialPort, Qt Concurrent, Qt Test | Comunicación CNC, cálculo asíncrono, pruebas | Las de Qt |

Aviso de licencias [H/R]: **Candle es GPL-3.0**. Copiar su código obligaría a distribuir Adza PCB Studio bajo GPL-3.0. Se recomienda reimplementar la funcionalidad, usando Candle y FlatCAM solo como referencia de comportamiento, salvo que se decida adoptar la GPL.

---

## 4. Riesgos técnicos principales (priorizados)

| # | Riesgo | Severidad | Mitigación |
|---|---|---|---|
| 1 | **Sin control de versiones**: cualquier refactorización es irreversible | Crítica | Inicializar git + `.gitignore` (excluir `build/`, `.qtcreator/`) antes de tocar código |
| 2 | **Geometría importada incorrecta** (unidades, ceros, arcos, macros, polaridad, coordenadas modales) → trayectorias CAM erróneas sobre cobre real | Crítica | Reescritura del parser con pruebas usando archivos reales de KiCad, Eagle, Fusion, Proteus y EasyEDA |
| 3 | Inversión de Y dentro del modelo → errores de espejo en la doble cara | Alta | Modelo en coordenadas Gerber (Y hacia arriba); toda transformación explícita y con nombre |
| 4 | Precisión numérica de las operaciones booleanas/offset con `QPainterPath` (aproximación flotante, sin offset nativo, lenta) | Alta | Clipper2 con enteros (p. ej. 1 unidad = 10 nm) |
| 5 | Diferencias entre firmwares (GRBL, grblHAL, FluidNC, Marlin): sondeo `G38.x`, compensación de altura, retención de avance, reinicio | Alta | Capa de controlador + postprocesador por firmware; empezar por **un** firmware confirmado |
| 6 | Seguridad: envío de G-code no validado, reinicio automático, falsa sensación de seguridad por la simulación | Alta | Validador previo obligatorio, máquina de estados del trabajo y bloqueo de inicio; documentar que el software no sustituye al paro de emergencia físico |
| 7 | Hardware de sondeo desconocido: una sonda de continuidad **no** detecta paredes de FR-4 (no conductoras) ni bordes de la placa | Alta | Confirmar el tipo de sonda antes de diseñar los ciclos de medición (ver §5) |
| 8 | Rendimiento con planos grandes (unión cuadrática, repintado completo) | Media | Unión por lotes en Clipper2, caché de `QPainterPath` por capa, cálculo en hilos |
| 9 | Interfaz bloqueada durante el cálculo | Media | `QtConcurrent` + cancelación cooperativa |
| 10 | Licencias (GPL de Candle) | Media | Ver §3 |

---

## 5. Recomendación: registro de PCB de doble cara

### 5.1 Alternativas evaluadas

Notación: σ = error de medición de un punto; L = separación entre referencias. Para dos referencias, el error angular es aproximadamente √2·σ/L y su efecto en el extremo de la placa es del orden de √2·σ. Con más puntos y mínimos cuadrados el error baja aproximadamente con 1/√N. **Las cifras concretas dependen de la repetibilidad real de la sonda y de la máquina, que aún no se ha medido**; no se afirma ninguna precisión sin esa medición.

| Criterio | **A. Fiduciales (3–4 agujeros pasantes)** | **B. Cuatro bordes** | **C. Híbrido bordes + fiduciales** | D. Pasadores mecánicos (alternativa adicional) |
|---|---|---|---|---|
| Relación con el cobre de la cara 1 | **Directa**: los agujeros se taladran en la misma sujeción que la cara 1 | Indirecta: los bordes del material no tienen relación garantizada con el patrón, salvo que la cara 1 también se haya referenciado a ellos | Directa (por fiduciales) | Directa si los agujeros de los pasadores se taladran en la sujeción de la cara 1 |
| Fuentes de error | Repetibilidad de la sonda, ajuste del círculo, rebaba del agujero | Rectitud del borde, rebabas, delaminación, escuadra del material, más el error de la sonda | La de A; los bordes solo acotan la búsqueda | Holgura pasador-agujero y perpendicularidad de los pasadores |
| Sonda necesaria | 3D o de contacto con coordenadas. **Con sonda de continuidad solo funciona si el contacto se produce en el anillo de cobre**, no en la pared de FR-4 | 3D mecánica o cámara. Una sonda de continuidad no detecta el borde de FR-4 | Igual que A | Ninguna |
| Puntos y tiempo | 3–4 agujeros × 4–8 toques ≈ 12–32 toques | ≥ 2–3 toques por borde ≈ 8–16 toques | A + B | Cero (montaje manual) |
| Detección de errores | Con 4 puntos existe redundancia: residuos y rechazo de valores atípicos | Buena con ≥ 3 puntos por borde (RANSAC) | La mejor | Ninguna: el error no se mide |
| Estimación de escala | Posible (similitud) con 3–4 puntos bien separados | Posible pero poco fiable (el corte del material no es preciso) | Posible | No |
| Coste | Bajo (un agujero por fiducial) | Bajo | Bajo-medio | Bajo (pasadores, taladrar el tablero de sacrificio) |
| Complejidad de software | Media | Media-alta | Alta | Muy baja |

### 5.2 Recomendación [R]

1. **Método principal: A, registro por 3–4 fiduciales pasantes taladrados en la misma sujeción que la cara 1**, con:
   - Medición del centro de cada agujero mediante ≥ 4 toques (recomendado 6–8) y ajuste geométrico de círculo (Kåsa como valor inicial y Gauss-Newton geométrico para refinarlo). Con una punta esférica de radio constante, el centro ajustado a los **centros de la bola** coincide con el centro del agujero; el radio ajustado es (radio del agujero − radio de la bola). Por eso no hace falta compensar el radio de la punta para obtener el centro, pero sí para validar el diámetro (control de calidad del agujero).
   - Agujero inicial de 3 mm con bola de 2 mm: holgura radial de 0,5 mm. Es suficiente, pero exige posicionar previamente con un error menor de unos 0,4 mm; por eso conviene una prealineación aproximada (manual o por bordes).
   - Modelo por defecto: **rígido 2D (Kabsch/Procrustes)**. La escala se calcula y se **informa**, pero solo se aplica si el usuario la habilita y está dentro de un umbral. Nunca se usa una transformación afín por defecto.
   - Con 4 puntos: ajuste con los 4, residuos individuales y prueba de "dejar uno fuera" para detectar una medición defectuosa.
2. **Método B (bordes)** como alternativa cuando no haya fiduciales, y como **prealineación** de A (eso es el método C). Es la evolución natural del `CenterFrameTool` existente.
3. **Método D (pasadores)** como opción "sin sonda", documentada con su limitación: no ofrece validación numérica del registro.

### 5.3 Ecuaciones del registro rígido 2D [R]

Puntos nominales **pᵢ** (ya reflejados según el eje de volteo elegido) y medidos **qᵢ**:

- Centroides: p̄ = Σpᵢ/N, q̄ = Σqᵢ/N; pᵢ' = pᵢ − p̄, qᵢ' = qᵢ − q̄
- Rotación: θ = atan2( Σ(p'ₓq'ᵧ − p'ᵧq'ₓ), Σ(p'ₓq'ₓ + p'ᵧq'ᵧ) )
- Traslación: **t** = q̄ − R(θ)·p̄
- Similitud (opcional): s = Σ(qᵢ'·R pᵢ') / Σ|pᵢ'|²
- Residuos: rᵢ = |qᵢ − (sR pᵢ + **t**)|; se informan el RMS y el máximo, y se comparan con la tolerancia que configure el usuario.

Volteo: la reflexión se aplica **antes** del registro y se define respecto a un eje físico explícito (volteo alrededor de X: y → 2·y₀ − y; alrededor de Y: x → 2·x₀ − x). El registro rígido posterior (det R = +1) corrige solo el error de colocación. Si el registro rígido obtuviera una reflexión, indicaría un volteo mal configurado: se debe detectar y bloquear.

---

## 6. Propuesta de arquitectura objetivo

Se mantiene **un solo ejecutable Qt** dividido en **bibliotecas estáticas CMake** con dependencias en una sola dirección (sin ciclos). La interfaz nunca habla con el puerto serie directamente.

```mermaid
flowchart TB
    subgraph UI["app/ui (Qt Widgets)"]
      Tabs[Pestañas: Proyecto · Previsualización · Operaciones · Calibración · Simulación · Control CNC]
      Viewer[Viewer2D / HeightMap3D]
    end
    subgraph Services["servicios"]
      Proj[project<br/>modelo + JSON]
      Safety[safety<br/>preflight, interlocks]
      Log[log/diagnostics]
    end
    subgraph Domain["núcleo (sin Qt Widgets)"]
      Geo[geometry<br/>Clipper2, transformaciones]
      IO[io<br/>Gerber, Excellon, G-code]
      Tools[tools<br/>biblioteca]
      CAM[cam<br/>registro de operaciones]
      Post[post<br/>GRBL, grblHAL…]
      Sim[sim<br/>simulación 2.5D]
      Cal[calib<br/>registro, círculo, rectas, RANSAC, heightmap]
    end
    subgraph HW["machine"]
      Ctrl[IController<br/>GrblController · FakeController]
      Ser[transporte<br/>QSerialPort]
    end
    UI --> Services
    UI --> Domain
    Services --> Domain
    CAM --> Geo
    CAM --> Tools
    IO --> Geo
    Post --> CAM
    Sim --> Post
    Cal --> Geo
    UI --> HW
    Safety --> HW
    Ctrl --> Ser
```

Decisiones clave [R]:

- **Unidades internas**: milímetros en `double` para el modelo; enteros de 10 nm para Clipper2. Sistema Y hacia arriba (como Gerber). La pantalla aplica su propia transformación.
- **Modelo de proyecto**: `Project` → `Layer` (archivo fuente, función, cara, geometría resuelta, color, visibilidad) · `Stock` · `BoardOutline` · `MachiningArea` · `MachineProfile` · `WorkCoordinateSystem` · `ToolLibrary` · `Operation[]` · `Calibration` (registro + mapa de alturas, separando **teórico** y **medido**) · `Toolpath[]` con trazabilidad (operación, herramienta, parámetros y *hash* de entrada).
- **Operaciones CAM como complementos**: interfaz `IOperation` con `parameters()`, `compatibleTools()`, `inputLayers()`, `generate(ctx, cancelToken)`, `validate()`, que devuelve `Toolpath` + advertencias.
- **Validación de límites**: sobre la **envolvente barrida** (offset de la trayectoria por el radio de la herramienta y, en cónicas, el radio efectivo a la profundidad), no sobre la línea central.
- **Controlador**: `IController` con capacidades declaradas (`supportsProbe`, `supportsFeedHold`, `supportsRealtimeOverrides`…), una máquina de estados del trabajo (Idle → Armed → Running → Paused → Stopping → Done/Faulted) y transmisión por conteo de caracteres en GRBL. `FakeController` para pruebas.
- **Seguridad**: `PreflightValidator` obligatorio antes de armar; confirmación explícita con resumen; nunca se inicia tras una reconexión; pausa por software, *feed hold* del controlador y paro físico se distinguen en la interfaz.
- **Persistencia**: proyecto `.adza` = ZIP (miniz) con `project.json` + archivos fuente originales + G-code generado.
- **Pruebas**: CTest + Qt Test, con geometrías sintéticas de transformación conocida y archivos Gerber/Excellon reales de varios generadores.

---

## 7. Plan de implementación priorizado

Cambio de orden respecto al prompt maestro [R]: **el control CNC básico (G) se adelanta a la calibración (F)**, porque todo sondeo (fiduciales, bordes, mapa de alturas) necesita el enlace con el controlador, y el `FakeController` permite probar la calibración sin máquina. Las matemáticas de registro (sin hardware) sí pueden adelantarse a la etapa C, porque son independientes y fáciles de probar.

| Etapa | Contenido | Criterios de aceptación |
|---|---|---|
| **0. Higiene** | git + `.gitignore`; eliminar `minizip` y `apertura.*`; estructura de carpetas `src/…`, `tests/`; CTest + Qt Test; registro de eventos básico | Compila en Debug/Release; `ctest` ejecuta ≥ 1 prueba; historial inicial en git |
| **B. Arquitectura** | Bibliotecas CMake; modelo de proyecto; interfaces `IOperation` e `IController`; esqueleto de pestañas | Compila sin dependencias circulares; el proyecto vacío se guarda y se vuelve a abrir sin pérdidas |
| **C. Importación y visualización** | Parser Gerber nuevo (tokenizador por `*`, `%FS` con L/T, `%MO`, G01/02/03, G74/75, D01/02/03 modales, aperturas con agujero, `%AM` con primitivas 1, 4, 5, 7, 20, 21, `%LP` ordenado, `%SR`, X2 `%TF`); parser Excellon (unidades, formato, herramientas, `G85` ranuras); detección de capas + asignación manual; visor con árbol de capas, colores, opacidad, ajuste, medición, caché | Pruebas con ≥ 5 placas reales de distintos generadores: área de cobre y caja contenedora frente a referencia (p. ej. gerbv) con error < 1 µm; archivos en pulgadas y con `%FSTAX` correctos; agujeros alineados con los pads |
| **D. Motor CAM** | Biblioteca de herramientas (cilíndrica, cónica en V con radio efectivo según profundidad, broca); material/WCS/áreas; aislamiento multipasada con detección de zonas inaccesibles; vaciado; perforación; contorneado con compensación y pestañas | Pruebas sintéticas: separación mínima garantizada, advertencia cuando la herramienta no cabe, trayectorias dentro de la envolvente autorizada |
| **E. G-code y simulación** | Postprocesador GRBL; lector de G-code; validador de límites; simulación 2.5D con reproducción, velocidad y estimación de tiempo | El G-code reimportado reproduce la trayectoria (error < 1 µm); una trayectoria fuera de límites queda bloqueada y resaltada |
| **G. Control CNC** (adelantada) | `QSerialPort`, GRBL 1.1, `FakeController`, estado, jog, cero de trabajo, envío con progreso, pausa/reanudación/cancelación, alarmas, preflight y confirmación | Pruebas con `FakeController`: desconexión, error, pausa y cancelación; sin arranque automático; prueba en máquina real en vacío (sin material) |
| **F. Calibración** | Registro rígido/similitud + residuos; ajuste de círculo; ajuste de rectas con RANSAC y esquinas; ciclos `G38.2`; mapa de alturas (rejilla, bilineal, segmentación del G-code, sin extrapolar) | Pruebas sintéticas: transformaciones conocidas recuperadas con ruido controlado; prueba física con un patrón medido |
| **H. Doble cara** | Selección del eje de volteo con esquema gráfico; fiduciales autogenerados con verificación de interferencias; flujo guiado cara 1 → volteo → registro → cara 2 | Simulación completa con `FakeController`; placa de prueba fabricada y desalineación medida |
| **I. Estabilización** | Pruebas de extremo a extremo según §21 del prompt maestro; documentación de limitaciones | Los 14 criterios de aceptación con resultados documentados |

---

## 8. Información necesaria antes de la Etapa B

Las siguientes decisiones cambian el diseño y deben confirmarse:

1. **Firmware del controlador** (GRBL 1.1, grblHAL, FluidNC, Marlin u otro) y placa controladora.
2. **Tipo de sonda disponible** (continuidad/placa de toque, sonda 3D mecánica, ¿cámara?).
3. **Área útil de la máquina** (X, Y, Z) y si dispone de finales de carrera / homing.
4. **Licencia deseada** del proyecto (para decidir si se puede reutilizar código GPL de Candle o hay que reimplementarlo).
5. **Autorización para la Etapa 0**: inicializar git, reorganizar carpetas y eliminar `minizip` y `apertura.*`.
