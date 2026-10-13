# Informe de etapas 0, B y C — Base del software

Fecha: 12-oct-2026 · Versión 0.2.0 · Autorización: aprobación del plan de auditoría por el usuario.

Datos de partida confirmados por el usuario:

* Máquina: **Genmitsu 3020-PRO MAX V2**, **GRBL 1.1h (32 bits)**, área útil **300 × 200 × 180 mm**.
* Sondas: **continuidad** y **3D mecánica** (ambas configurables). Sin cámara.
* Licencia: **MIT**.

## 1. Resumen de cambios

**Etapa 0 (higiene)**
* Repositorio git inicializado (`d35bb03` = estado original intacto), `.gitignore` y `.gitattributes`.
* Eliminado código muerto: `apertura.*` (no se compilaba), `external/minizip` (no se usaba y exigía zlib), `external/miniz/examples`.
* Nueva estructura `src/core` (C++17 puro), `src/app/services` (Qt Core/Gui), `src/app/ui` (widgets), `tests/`.
* Licencia MIT y avisos de terceros; README.

**Etapa B (arquitectura básica)**
* Núcleo independiente de Qt: geometría, Gerber, Excellon, clasificación de capas y perfil de máquina. Es la parte crítica para la precisión y se puede probar sin interfaz.
* Convención única: **mm, eje Y hacia arriba**. El visor invierte Y solo en su transformación de pantalla; el modelo ya no se altera (en el código anterior el parser invertía Y).
* Modelo de proyecto (`ProjectModel`) con capas, función asignada (automática o manual), color, opacidad y visibilidad.
* Perfiles de máquina persistentes en JSON (uno por archivo, escritura atómica) con perfil activo.

**Etapa C (importación y visualización)**
* Intérprete Gerber reescrito (ver §3).
* Intérprete Excellon nuevo.
* Detección de la función de la capa: X2 → extensión → nombre → `%IN/%LN`; nunca supone cobre si la cara o el tipo son ambiguos.
* Importación en segundo plano (`QtConcurrent`) de archivos sueltos o ZIP (con subcarpetas); los archivos no reconocidos se omiten con un mensaje.
* Interfaz con 6 pestañas (Proyecto, Previsualización, Operaciones, Calibración, Simulación, Control CNC). Las pestañas pendientes muestran qué harán y en qué etapa, **sin botones falsos**.
* Visor: zoom al cursor, desplazamiento, ajuste a la vista (F), rejilla adaptativa 1-2-5, área útil de la máquina, caja y dimensiones de las capas visibles, medición de distancia (M), coordenadas del cursor.
* Panel de capas (visibilidad, función, color, opacidad, estadísticas y motivo de la detección) y panel de mensajes con filtro.
* Diálogo de perfiles de máquina: crear, duplicar, renombrar, eliminar, activar, validar en vivo y editar las sondas.
* El panel «Centrar marco» original se conserva en la pestaña Calibración como vista previa **desactivada**.

## 2. Archivos

| Estado | Archivos |
|---|---|
| Nuevos | `src/core/**`, `src/app/**`, `tests/**`, `external/clipper2/**`, `external/doctest/**`, `LICENSE`, `README.md`, `docs/ETAPA_0_B_C.md`, `.gitignore`, `.gitattributes` |
| Reescritos | `CMakeLists.txt` |
| Movidos | `centerframetool.*` → `src/app/ui/CenterFrameTool.*` (sin cambios funcionales; se añadió `#include <QDebug>`) |
| Eliminados | `adza_pcb_studio.{h,cpp,ui}`, `main.cpp`, `gerber.*`, `gerberparser.*`, `pcbviewer.*` (sustituidos), `apertura.*`, `external/minizip/`, `external/miniz/examples/` |

## 3. Decisiones técnicas

| Decisión | Motivo |
|---|---|
| **Clipper2** (Boost 1.0) para booleanas y offsets | Aritmética entera robusta; base para aislamiento y compensación de herramienta. `QPainterPath` no ofrece offsets y sus booleanas son lentas e imprecisas |
| Precisión Clipper2 de 6 decimales | Clipper2 2.x escala por 2^n: con 5 decimales se observó un redondeo de ~4 nm (medido); con 6 es ≈1 nm |
| Arcos y círculos con error de cuerda ≤ 2 µm | Muy por debajo de la resolución de una fresadora de escritorio; probado |
| Tokenización por `*` y `%` (no por líneas) | La especificación separa comandos por `*`; el parser anterior fallaba con palabras combinadas o coordenadas modales |
| Polaridad aplicada **en orden** | Un objeto claro solo borra lo dibujado antes (especificación) |
| Trazos circulares como «estadios» por segmento | Equivale exactamente al engrosado con extremos y uniones redondos; 2–4× más rápido que `InflatePaths` en placas reales |
| Unión por bloques en orden de Morton (128) + una unión final | Medido: `1.grb` (35 000 objetos) pasó de **8,0 s a 1,8 s**; `artwork_1.grb` de 2,5 s a 0,66 s |
| Funciones obsoletas (`IPNEG`, `IR`, `MI`, `OF`, `SF`, `AS`) no se aplican y se informan como **error** | Mejor bloquear que mostrar una geometría transformada en silencio |
| Perfil por defecto con avances y RPM **conservadores** | No se conocen `$110–$112` ni `$30` de la máquina; se marcan «a verificar» |
| Sonda de continuidad: solo Z | No puede detectar FR-4 (bordes, paredes de agujeros); la interfaz lo explica |

## 4. Pruebas ejecutadas

Compilado y probado en Linux con GCC 13 y Qt 6.11.1 (compilado desde el código fuente oficial); el núcleo también pasa por clang sin avisos (`-Wall -Wextra -Wshadow`). **No se ha compilado todavía con MinGW en Windows.**

| Suite | Casos | Aserciones | Resultado |
|---|---|---|---|
| `adza_core_tests` | 45 | 1 160 | ✅ |
| `adza_app_tests` | 5 | 52 | ✅ |
| `adza_ui_tests` | 2 | 22 | ✅ |

Ejemplos de lo que se verifica con áreas calculadas a mano: círculo con agujero, rectángulo, oblongo, polígono; trazos y uniones; pulgadas → mm; `FSTAX`; coordenadas modales y negativas pequeñas; palabras combinadas (`G01X…D01`, `G54D10`); arcos G74/G75 (horario, antihorario, círculo completo); regiones con agujero por corte y con arcos; `G01` suelto dentro de una región; polaridad en orden; step & repeat; LR/LS/LM; macro `RoundRect` de KiCad 7+; macros con exposición desactivada y térmicos; bloques `%AB`; atributos X2; entradas corruptas sin fallos. En Excellon: KiCad, `INCH,LZ/TZ`, formato explícito, ranuras G85, repetición R, fresado M15/G01/M16 y cabecera sin `%`.

**Prueba de humo con archivos reales** (63 casos de prueba y 100 archivos de placas de ejemplo del proyecto gerbv; usados solo localmente, no se incluyen en el repositorio): **ningún fallo**. Placa más pesada: 1,8 s. Los avisos que aparecen corresponden a construcciones obsoletas o a arcos con radios redondeados por el generador; se resumen en un único mensaje por archivo.

**Prueba visual** (capturas sin pantalla): placa *Ruthie* (extensiones estilo Altium), clasificada al 100 % por extensión; ZIP de gEDA con nombres ambiguos marcados como «Sin asignar ⚠».

## 5. Limitaciones y errores conocidos

* No compilado aún con MinGW/Windows (pendiente de que lo compiles en Qt Creator).
* Excellon: el fresado en arco (G02/G03) se aproxima con una recta (se avisa); `G93` (cero) y patrones `M25/M02` se ignoran (se avisa).
* Gerber: las funciones de imagen obsoletas citadas en §3 no se aplican (error visible).
* Trazos con apertura no circular sobre arcos (prohibidos por la especificación) se aproximan.
* El visor redibuja las rutas completas en cada repintado; con placas muy grandes y mucho zoom puede ir lento (pendiente: caché por mosaicos).
* El área de la máquina se dibuja en el origen de los archivos: todavía no existe sistema de coordenadas de trabajo (Etapa D).
* Todavía no se puede guardar el proyecto (Etapa D).

## 6. Criterios de aceptación de esta etapa

| Criterio | Estado |
|---|---|
| Compila sin dependencias circulares; núcleo sin Qt | ✅ (Linux) · ⏳ Windows/MinGW |
| Gerber: unidades, formato L/T, aperturas con agujero, macros, arcos, regiones, polaridad, SR | ✅ pruebas sintéticas |
| Excellon: unidades, LZ/TZ, herramientas, metalizado, ranuras | ✅ |
| Archivos reales sin fallos | ✅ 160+ archivos |
| Capas ambiguas no se asignan como cobre | ✅ |
| Perfil de máquina se guarda, recarga, renombra y valida | ✅ pruebas de servicio y de interfaz |
| Importación sin bloquear la interfaz | ✅ |
| Contraste con una herramienta de referencia (gerbv) del área de cobre (< 1 µm) | ⏳ pendiente: no hay gerbv disponible en el entorno de pruebas |

## 7. Riesgos antes de la Etapa D

1. Validar en tu Windows (MinGW) y con tus propios Gerber de Fusion/Proteus/KiCad.
2. Definir el sistema de coordenadas de trabajo y el material antes de cualquier trayectoria.
3. Los avances y las RPM del perfil son provisionales: hay que leerlos de la máquina (`$$`).

## 8. Propuesta para la Etapa D

1. Modelo de material bruto, contorno final, área de mecanizado, zonas excluidas y origen de trabajo; guardado del proyecto (`.adza`).
2. Biblioteca de herramientas (fresa cónica en V con radio efectivo según profundidad, fresa cilíndrica, broca).
3. Primera operación: **aislamiento de pistas** (multipasada, detección de zonas inaccesibles), con validación de la envolvente de la herramienta.
4. Después: perforación, contorneado con pestañas y vaciado.
