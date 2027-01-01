# Propuesta v0.12 — revisión tras el primer corte real por secciones

Estado revisado: v0.11.13 (commit 2eecf61). Este documento es una propuesta: **no hay código cambiado**.
Al final está la lista de decisiones que hacen falta para empezar.

---

## 1. Problemas reportados durante el corte

A esta máquina solo me llegaron dos mensajes del usuario durante el corte: «me dice que el corte ya se hizo» (tras simular) y «cómo olvido la medición de fiduciales de la máquina simulada». Si hubo más, hace falta que se reenvíen. Los demás problemas salen del mensaje de las 16:12.

| # | Problema | Causa en el código | Corrección propuesta |
|---|---|---|---|
| 1.1 | Tras simular, el real dice «el corte ya se hizo» | `CncPage::markSectionProgress` escribe `SectionPlan::done` y `Section::cut` sin mirar si la máquina es la simulada | Punto 2: estado separado para el simulador |
| 1.2 | Las mediciones de la simulación siguen ahí (alineaciones, 1a, «última alineación», taladrados, última herramienta) | `finishSectionFit`, `measureFirstEdges`, `markSectionProgress(-2)` y `noteLastCut` guardan en el plan sin distinguir la máquina | Punto 2 + «Olvidar mediciones» |
| 1.2b | La vista ampliada pinta los fiduciales previstos y «Ir al fiducial previsto» mueve la máquina con la alineación de la simulación | `CalibrationPage::predictedSectionFiducial` usa `Section::fit` si existe, sea de la máquina que sea | Con el estado separado (punto 2) desaparece. Además: no usar una pose simulada con la máquina real y avisar si la pose usada tiene más de N horas o un G54 distinto |
| 1.3 | Cambios de herramienta innecesarios | **Bug A** (`CncPage::loadSectionJob`): cada archivo de la sección después del primero se marca `toolChange = recalibrateZ = true`, **aunque la herramienta sea la misma** (p. ej. dos programas con la misma fresa, o la misma herramienta partida en dos grupos). Además, «Continuar con la última herramienta» (`orderGroups`) gira los grupos sin tener en cuenta el orden de las operaciones | Punto 3 |
| 1.4 | En la última sección cortó la placa (contorno pasante) antes que los taladros | **Bug B** (`calib::groupPieces`, Sections.cpp): agrupa por (programa, herramienta) **juntando tramos no consecutivos**. Un programa con T1 vaciado → T2 broca → T1 contorno queda como [T1: vaciado + contorno] → [T2: taladros], y el contorno pasante se corta antes que los taladros. Además, `orderGroups` puede poner primero el grupo de la herramienta con la que acabó la sección anterior, que suele ser la del contorno | Punto 3: orden por operaciones consecutivas, con restricciones |
| 1.5 | Un corte ya hecho no se puede volver a mandar | `loadSectionJob` → «La sección N no tiene nada por cortar» y `return false` | Avisar y preguntar «¿Volver a cortarla entera?»; nunca bloquear |
| 1.6 | La sonda baja demasiado en el agujero | `wallProbeDepth` (ProbeRoutines.cpp) pone la punta a mitad entre −espesor y −r: con madera de 18 mm y bola Ø2, **la punta baja 9,5 mm** y el taladrado es de 12 mm | Punto 7: contacto a 1–1,5 mm bajo la superficie |
| 1.7 | El corte quedó algo recorrido entre secciones | Varias causas posibles; la más probable es la excentricidad sonda↔husillo combinada con alinear una sección por bordes (1a) y otra por fiduciales | Punto 6 |
| 1.8 | ¿El mapa de alturas se aplica a las secciones? | **No.** `loadSectionJob` no aplica el mapa (solo `loadProjectJob`) | Punto 5 |
| 1.9 | Alineación duplicada («1a» en Secciones y «Bordes») | Son dos rutas a `probeEdges` con datos separados (`SectionPlan::firstEdges` y `SideCalibration::edges`) | Punto 4: «Poses» |

---

## 2. Simulador frente a máquina real

**Diagnóstico.** Todo lo que se hace con la máquina simulada se escribe en el proyecto como si fuera real: lo hecho, «cortada», la alineación de cada sección, 1a con su G54, la «última alineación», «fiduciales taladrados», la última herramienta y el mapa de alturas. Por eso el corte real dijo «ya se hizo», y una alineación simulada podía reutilizarse por error (la comprobación del G54 solo lo detecta si el cero XY no coincide).

**Propuesta (recomendada): un estado de ensayo separado.**

- Nuevo `ShopState` con todo lo que depende de la máquina y la colocación: `done`/`cut`, poses (punto 4), `fiducialsDrilled`, `lastCut`, mapas por pose. El proyecto guarda dos: `real` y `ensayo`.
- Con la máquina simulada activa se lee y escribe `ensayo`; con la real, `real`. Lo del simulador nunca aparece en la máquina real.
- Al empezar un ensayo (primera vez que se conecta el simulador en la sesión), `ensayo` puede partir de una copia de `real`, para ensayar «lo que falta», o vacío. Se pregunta una vez.
- Indicador claro en Dispositivo: «Estado de: máquina simulada (ensayo)» / «máquina real».
- **Alternativa más sencilla:** no guardar nada del simulador (solo en memoria). Riesgo: se pierde el ensayo al cerrar. La recomiendo menos.

**En Dispositivo** (no solo en Preparar):

- «Olvidar lo cortado»: de una sección o de todas, con confirmación y deshacer.
- «Olvidar mediciones»: de una sección o de todas (poses, 1a, «taladrados»), con confirmación y deshacer.
- **Reenviar lo ya hecho:** si la sección no tiene nada pendiente, preguntar «Ya está cortada. ¿Volver a cortarla entera?» (por defecto «No», pero permitido). Añadir también «Incluir lo ya hecho» al cargar una sección, para repasar.

Archivos: `Calibration.h` (SectionPlan → ShopState), `ProjectFile.cpp`, `CncPage.cpp`, `CalibrationPage.cpp`, `SectionPanel.cpp`, `MainWindow.cpp`. Riesgo: medio (cambia dónde se guardan los datos; migración: lo existente pasa a `real`). Tamaño: **M**.

---

## 3. Orden de las operaciones

**Algoritmo actual (v0.11.11).**

1. `groupPieces` hace un grupo por (programa, herramienta), juntando todo lo de esa herramienta aunque no sea consecutivo (bug B).
2. `orderGroups` pone primero el grupo de la herramienta con la que acabó la sección anterior y deja los demás en orden de programa.
3. «No mezclar» corta ese programa en todas las secciones antes que los demás.
4. Cada archivo después del primero es un cambio de herramienta, con Z0 obligatorio, aunque la herramienta sea la misma (bug A).

**Por qué falló en su corte.** Con un programa típico de Fusion (por ejemplo T1 vaciado/grabado → T2 taladros → T1 contorno pasante):

- El bug B junta vaciado y contorno de T1 en un grupo: el contorno se corta antes que los taladros. Es exactamente lo que vio en la última sección.
- «Continuar con la última herramienta» empieza la sección siguiente con T1 si la anterior acabó con T1, lo que adelanta otra vez el contorno.
- El bug A añade pausas con Z0 entre archivos de la misma herramienta.

No tengo su G-code en esta máquina para contar los cambios exactos de su corte. Con ese patrón y 3 secciones:

| Variante | Cambios de herramienta | Contorno al final |
|---|---|---|
| v0.11.11 | entre 2 y 5, según secciones y programas | no |
| Propuesta, por sección | 2 por sección (6) | sí, siempre |
| Propuesta, «por operación» | 2 en total | sí |

En la variante «por operación» se recoloca la placa 9 veces (3 operaciones × 3 secciones) en vez de 3. Si me pasan el archivo, cuento los cambios exactos de antes y después.

**Algoritmo propuesto.**

1. **Operaciones**, no herramientas: se recorre cada programa en orden y una operación es un tramo **consecutivo** con la misma herramienta. Se separa además por comentarios de operación de Fusion (`(2D Contour1)`, `(Drill1)`…), si existen.
2. Se clasifica cada operación:
   - **pasante**: alguna trayectoria baja a ≥ espesor − 0,1 mm, o es un contorno que libera material;
   - **taladro**: solo bajadas en Z, sin avance en XY;
   - **interior**: el resto.
3. **Restricciones duras** dentro de cada sección:
   - se respeta el orden original de las operaciones que se tocan, es decir, que se solapan en XY con el radio de herramienta;
   - lo pasante va siempre al final de la sección y después de todo lo interior y los taladros que estén dentro de su contorno;
   - lo que pasa por un fiducial va al final de la última sección (como ahora).
4. **Objetivo**: minimizar el número de cambios de herramienta. Con las restricciones de arriba es un orden topológico con mínimas transiciones; hay pocas operaciones (menos de 20), así que se resuelve exacto (búsqueda con poda) o con una heurística voraz por herramienta. Dos operaciones seguidas con la misma herramienta (también de programas distintos) van en el **mismo archivo, sin pausa**.
5. **Estrategia global**, a elegir:
   - **«Por sección»** (por defecto): todo lo de una sección y luego la siguiente. La sección siguiente puede empezar con la herramienta con la que acabó la anterior solo si las restricciones lo permiten (nunca adelantar lo pasante).
   - **«Por operación»**: cada operación en todas las secciones antes de la siguiente (sustituye a «No mezclar»). Menos cambios de herramienta, pero más recolocaciones y mediciones de la placa.
   - La interfaz muestra los dos totales («N cambios de herramienta · M recolocaciones») para decidir.

**Interfaz: «Plan de corte»** (Dispositivo, y resumen en Preparar).

- Una tabla con una fila por paso: `Sección k · operación (programa, herramienta Ø, tipo) · trozos · estado`.
- Se reordena arrastrando o con ↑↓, y cada paso se puede activar o desactivar.
- Botón «Orden automático» y totales en vivo (cambios de herramienta, recolocaciones).
- Si el orden manual rompe una restricción (por ejemplo, un pasante antes de los taladros de su zona), sale un aviso en rojo. Avisa, pero no bloquea.
- «Cargar el siguiente paso» o «Cargar la sección k» usan este plan. Se guarda en el proyecto (estado real o de ensayo).

Archivos: `Sections.h/.cpp` (operaciones, clasificación, orden), `CncPage.cpp`, `SectionPanel` → nuevo `CutPlanPanel`, `ProjectFile.cpp`. Riesgo: medio-alto (es el núcleo del corte); se cubre con pruebas sobre programas de tipo Fusion. Tamaño: **L**.

---

## 4. Unificar la alineación: «Poses»

**Diagnóstico.** Hoy hay tres sitios con alineaciones parecidas: Bordes (de la cara, para el trabajo completo), 1a en Secciones (`firstEdges`) y los fiduciales de cada sección (`Section::fit`). A eso se suman «usar la alineación de los bordes», «reutilizar la última» y «asignar a otra sección». Se repiten operaciones y es fácil confundirse.

**Modelo propuesto.**

```
struct Pose {
    std::string id, name;          // «Sección 2 — fiduciales 14:32», editable
    enum Kind { CornerBL, CornerBR, CornerTL, CornerTR, FourSides, Fiducials, Nominal, Manual } kind;
    Rigid2D t;                     // placa → trabajo (giro + desplazamiento)
    double residualMax, residualRms; // del ajuste (bordes: rms de los bordes)
    double edgeError;              // error estimado en el extremo (σ/d o el de los bordes)
    double wcoX, wcoY, wcoZ; bool wcoKnown;   // G54 al medir
    std::string date; bool simulated;         // máquina con la que se midió
    std::vector<FiducialMeasurement> fiducials; EdgeResult edges;  // los datos medidos
};
// ProjectCalibration::poses (en ShopState: real / ensayo)
```

- **Pestaña Bordes**, con modos: esquina inferior izquierda, inferior derecha, superior izquierda, superior derecha (2 caras) y cuatro lados. Cada medición pide un nombre (con uno propuesto) y crea una Pose. Se mantienen el tramo y los puntos de cada cara (lo de la v0.11.6) y la vista previa.
- **Secciones**: desaparece «1a». Quedan:
  - «Taladrar fiduciales», eligiendo una Pose (o «Nominal: X0 Y0 sin giro»);
  - «Medir fiduciales», que crea una Pose y la propone para la sección;
  - «Cargar el corte», con un **selector de Pose** (por defecto la última medida para esa sección).

  «Asignar a otra sección», «reutilizar» y «usar 1a» pasan a ser «elegir la pose» en el selector.
- **Pestaña del programa completo** (Dispositivo → cargar el trabajo): el selector «Alineación: ninguna / Pose…» sustituye a «Alinear por fiduciales / bordes».
- **Al elegir una pose**: se comprueba el G54 (como ahora). Una pose simulada no se puede usar con la máquina real.
- **Gestión**: lista de poses (renombrar, borrar, ver residuo y fecha).
- **Migración**:
  - `firstEdges` → «Bordes inferior/izquierdo (1a)»;
  - `Section::fit` → «Sección N (fiduciales)», asignada a esa sección;
  - `lastFit` se marca como la última;
  - los Bordes de la cara → «Bordes (cara superior)».
- **Modo PCB a doble cara**: sus fiduciales de volteo se quedan como están (otro flujo). Solo cambian el modo estándar y las secciones.

Archivos: `Calibration.h/.cpp`, `ProbeRoutines` (más esquinas en `probeEdges`: generalizar `bottomLeft` a la esquina elegida), `CalibrationPage.cpp` (Bordes, Secciones), `CncPage.cpp` (selector), `ProjectFile.cpp` (migración). Riesgo: alto, porque toca mucho; conviene hacerlo en dos commits (modelo y migración; después interfaz). Tamaño: **L**.

---

## 5. Mapa de alturas en las secciones

**Hoy no se aplica** al corte por secciones. El mapa medido en la pestaña de calibración solo se aplica al trabajo completo.

**Por qué no basta un mapa de la placa.** La altura real mezcla dos cosas: el espesor de la placa, que viaja con ella, y la planitud de la base de la máquina, que no se mueve. Al mover la placa entre secciones cambia la combinación, y además el Z0 se vuelve a fijar en cada sección. Transformar un mapa en coordenadas de la placa solo corregiría la primera parte.

**Propuesta.**

- El mapa pertenece a una Pose (colocación).
- En Secciones, «Medir el mapa de esta sección»: la zona es la sección ∩ lo que corta ese paso, con «Desactivar los que no están sobre el G-code» aplicado por defecto, para que sean pocos puntos.
- Se guarda con la Pose. Al cargar el corte de la sección con esa pose, se aplica (opción «Aplicar mapa», marcada si existe).
- El punto de referencia del mapa es donde se fija el Z0 en el diálogo de cambio de herramienta (como ahora).
- Si la pose no tiene mapa, sale un aviso, no un bloqueo.

Archivos: `CalibrationPage.cpp`, `CncPage::loadSectionJob` (aplicar las correcciones al texto transformado, como `loadProjectJob`), `Calibration.h`. Riesgo: medio. Tamaño: **M**.

---

## 6. Precisión: por qué quedó «un poco recorrido»

Para afinar el diagnóstico necesito saber:

- cuánto se desplazó y hacia dónde;
- si el desplazamiento es igual en toda la unión (traslación) o crece con la distancia (giro o escala);
- cómo se alineó cada sección (¿la 1 con 1a o con fiduciales?);
- qué residuos mostró al medir.

Fuentes de error, con números (bola Ø2, fiduciales Ø6, separación d ≈ 160 mm, secciones de 280 mm):

| Fuente | Magnitud típica | ¿Descuadra entre secciones? |
|---|---|---|
| **Excentricidad sonda↔husillo** (la bola no está en el eje de la fresa; depende de cómo entra en la pinza) | 0,02–0,2 mm | **Sí, si se mezclan alineaciones.** Con desfase o, lo medido por la sonda queda desplazado −o. Los agujeros taladrados desde 1a quedan en diseño − o, y al medirlos con la sonda se ven en diseño − 2o. La sección alineada por 1a corta en −o y las alineadas por fiduciales en −2o: **descuadre = o**. Si todas se alinean por fiduciales, coinciden entre sí (todo el trabajo queda desplazado 2o respecto a los bordes). El simulador no modela este desfase, así que las pruebas no lo podían ver |
| Alineación por bordes (1a) | 0,09 mm en la simulación (bordes perfectos); en madera real, más (canto irregular) | Sí, si una sección usa 1a y otra fiduciales |
| Error de giro por fiduciales | σ/d = 0,02/160 = 1,25·10⁻⁴ rad → 0,035 mm a 280 mm | Poco (se suma en los extremos) |
| Repetibilidad de la sonda | 0,005–0,01 mm | No |
| Lobulado de la sonda (fuerza de disparo distinta según la dirección) | 0,005–0,02 mm | No: es el mismo sesgo en todos los fiduciales y se compensa |
| Holgura (backlash) en X/Y | 0,02–0,08 mm en una 3020 | Poco en la medición (con 3 contactos a 120°, el radio crece y el centro casi no se mueve si la holgura es igual en X e Y; si no, el sesgo es constante). En el corte afecta igual en ambas secciones |
| Agujero no cilíndrico o inclinado (hélice en madera, husillo no perpendicular) | inclinación de 0,1° × 8,5 mm de profundidad = 0,015 mm | Constante; **midiendo a poca profundidad (punto 7) baja** |
| Madera blanda: el contacto aplasta la pared; 6 contactos por fiducial y sección | 0,01–0,03 mm, puede crecer con cada medición | Algo: el agujero se va «gastando» |
| Pasos/mm (escala) | 0,1 % → 0,28 mm en 280 mm | **Poco entre secciones**: es una escala uniforme alrededor de los fiduciales, la misma en ambas; deforma el conjunto. Se ve como residuo (0,1 % × 80 mm ≈ 0,08 mm) |
| Escuadra de los ejes | 0,1° → 0,5 mm a 280 mm | Igual: deforma el conjunto y casi no descuadra la unión |
| Redondeo en `transformProgram` | 4 decimales: menos de 0,0001 mm | No |
| Sentido del ajuste | Revisado: `fitRigid` es placa → trabajo y `loadSectionJob` aplica exactamente `t` (a = cos, b = −sin, c = sin, d = cos, e = tx, f = ty), igual que `Rigid2D::apply`. Las pruebas de unión lo confirman a 0,02 mm | No |
| La placa se movió al apretar los clamps después de medir | variable | Sí |

**Lo más probable:** excentricidad sonda↔husillo combinada con haber alineado la sección 1 con 1a (como proponía la v0.11.7) y las demás con fiduciales, o el error propio de 1a en madera.

**Correcciones propuestas.**

1. **Calibrar el desfase XY sonda↔fresa** (nuevo `ProbeConfig::xyOffset`, guardado en el perfil de máquina). Es automático: justo después de taladrar los fiduciales con el husillo (posiciones mandadas C_i) y de medirlos con la sonda sin mover la placa (M_i), o = media(M_i − C_i). La dispersión entre los tres da también el desvío de la broca. A partir de ahí, todas las medidas XY de la sonda se corrigen con +o. Se muestra en el panel: «Desfase de la sonda: X 0,07 · Y −0,03 mm».
2. Recomendar (y hacer por defecto) **alinear todas las secciones por fiduciales**, también la 1, justo después de taladrar. 1a sirve solo para taladrar.
3. Medir a poca profundidad (punto 7) y una sola pasada fina tras la de búsqueda, para gastar menos la pared.
4. **Modelar en el simulador** el desfase de la sonda, la holgura y la escala, para que las pruebas vean estos efectos.

**Pruebas de diagnóstico para el usuario** (se pueden añadir como asistente en Calibración):

1. **Repetibilidad**: medir el mismo fiducial 5 veces sin mover nada. La desviación del centro debería ser menor de 0,01 mm.
2. **Desfase sonda↔fresa**: taladrar (o fresar) un agujero de Ø6 en un trozo de prueba en X10 Y10 y medirlo con la sonda. La diferencia es o. Repetir tras sacar y volver a meter la sonda en la pinza: si cambia, hay que calibrar cada vez que se monta.
3. **Unión entre secciones**: grabar una cruz de 20 mm a caballo de la unión en las dos secciones (0,2 mm de profundidad) y medir la separación con lupa o calibre. Da directamente el error real.
4. **Pasos/mm y escuadra**: cortar una línea de 200 mm en X y otra en Y, y medirlas con calibre o regla de acero. Cortar un rectángulo de 200 × 150 mm y medir sus diagonales; la diferencia da la escuadra.
5. **Holgura**: con un comparador, o midiendo el mismo agujero acercándose desde lados opuestos.

Archivos: `MachineProfile.h/.cpp` (`xyOffset`), `ProbeRoutines.cpp` (aplicarlo), `CalibrationPage.cpp` (calibración automática y asistente), `VirtualCnc` (desfase, holgura, escala). Riesgo: bajo-medio. Tamaño: **M**.

---

## 7. Profundidad de la medición en la pared del agujero

**Hoy.** `wallProbeDepth(r, T)` pone la punta en (−T + 0,15 + (−r − 0,15)) / 2. Con T = 18 mm y r = 1 mm, la punta queda a **−9,5 mm** y el centro de la bola a −8,5 mm. El taladrado de los fiduciales es de min(T + 0,3; 9,5 + 1 + 1,5) = **12 mm**.

**Geometría.**

- Con la pared vertical, la bola la toca en su ecuador: el contacto está a la altura del **centro** de la bola, h bajo la superficie.
- Hace falta h > 0. Además conviene evitar el borde superior del agujero, que tiene rebaba, chaflán o fibras levantadas en madera: h ≥ 0,8 mm.
- La punta baja a h + r. El agujero tiene que tener al menos h + r + 0,5 mm de profundidad.
- La bola tiene que caber con holgura: R ≥ r + 0,2 (con Ø6 y bola Ø2, R − r = 2 mm: sobra).
- En la primera pasada, el desplazamiento lateral ya está calculado con `rEff = r`, porque el contacto se hace en el ecuador.

**Propuesta.**

- Campo **«Contacto en la pared: h mm bajo la superficie»**, por defecto **1,2 mm**, entre 0,8 y 5. El usuario pidió «1 mm o un poco más».
- La punta baja a h + r = **2,2 mm** con la bola Ø2, en vez de 9,5.
- El taladrado de los fiduciales pasa a h + r + 1,0 = **3,2 mm**, en vez de 12. Es más rápido, desvía menos la broca y en la hélice con fresa son 7 vueltas en lugar de 24.
- Si el material es más fino que h + r + 0,5, se limita como ahora.

Archivos: `ProbeRoutines.cpp` (`wallProbeDepth` → h configurable), `Sections.cpp` (`fiducialDrillDepth`), `HoleParams`, `CalibrationPage.cpp` (campo). Riesgo: bajo. Tamaño: **S**.

---

## 8. Otros riesgos y mejoras de los algoritmos

- **Bug A** (cambio de herramienta con Z0 aunque sea la misma herramienta) y **bug B** (grupos no consecutivos): se corrigen en el punto 3; son los que más daño hacen.
- El simulador es demasiado ideal: sin desfase de la sonda, sin holgura y con la escala exacta. Por eso las pruebas daban 0,02 mm. Propuesta en 6.4.
- **Desgaste del fiducial**: 2 pasadas × 3 contactos por sección y por fiducial. Proponer 1 pasada de búsqueda rápida + 1 fina, y avisar si el diámetro medido crece más de 0,05 mm entre secciones (pared aplastada).
- **Contornos pasantes partidos entre secciones**: al partirse en el borde, la pieza puede soltarse antes de terminar la otra sección. Propuesta: dejar «puentes» (tabs), o que el plan avise de que el pasante parte la placa y lo deje para el final del todo.
- **Comprobación del recorrido** al cargar una sección: hoy depende del signo de MPos para decidir si el espacio es positivo o negativo. Con homing configurado, usar `$#`/`$$` para saberlo seguro.
- **«Recargar G-code»** y **mover un programa** usan `remapDone`: con muchas trayectorias es O(n·m). Con 10 000 trozos tardaría; conviene indexar por el primer punto (rejilla de 0,05 mm).
- **Auditoría del G-code de cada sección** antes de enviar: simular el archivo de la sección contra la placa (como Simular) y avisar de bajadas en rápido o de algo que corte fuera de la sección.
- **Registro**: guardar en el proyecto, por sección, la pose usada, el residuo, el desfase de la sonda y la herramienta. Sirve para diagnosticar después cortes como este.

---

## Orden de trabajo propuesto y tamaños

| Versión | Contenido | Tamaño |
|---|---|---|
| v0.12.0 | Punto 7 (profundidad) + bugs A y B (correcciones mínimas del orden: grupos consecutivos y sin pausa con la misma herramienta) + reenviar lo hecho con aviso | S–M |
| v0.12.1 | Punto 2 (estado real / ensayo) + «Olvidar lo cortado» y «Olvidar mediciones» en Dispositivo | M |
| v0.12.2 | Punto 6 (desfase sonda↔fresa automático + simulador con desfase, holgura y escala + asistente de diagnóstico) | M |
| v0.12.3 | Punto 3 completo (operaciones, restricciones, optimización, «Plan de corte» editable) | L |
| v0.12.4–5 | Punto 4 (Poses: modelo y migración; después interfaz y Bordes con esquinas) | L |
| v0.12.6 | Punto 5 (mapa por pose en las secciones) | M |

## Decisiones que hacen falta

1. ¿Estado separado real/ensayo, guardado en el proyecto (recomendado), o no guardar nada del simulador?
2. Al empezar un ensayo, ¿copiar el estado real («ensayar lo que falta») o empezar vacío? ¿Preguntar cada vez?
3. Estrategia de orden por defecto: «Por sección» (menos recolocaciones) o «Por operación» (menos cambios de herramienta). ¿Se mantiene «No mezclar» como opción por programa o se sustituye por «Por operación»?
4. ¿Reordenar a mano permite romper las restricciones (aviso rojo) o lo impide?
5. Contornos pasantes partidos entre secciones: ¿puentes (tabs) automáticos, solo aviso, o dejarlos al final del todo?
6. Poses: ¿sustituyen también a «Alinear por bordes / fiduciales» del trabajo completo en Dispositivo? ¿Se conserva el flujo de doble cara (PCB) aparte?
7. Profundidad de contacto en la pared: ¿1,2 mm por defecto (rango 0,8–5)? ¿Taladrar los fiduciales solo hasta h + r + 1 mm (3,2 mm)?
8. Desfase sonda↔fresa: ¿calibrarlo automáticamente cada vez que se taladran los fiduciales y aplicarlo siempre, o solo con el asistente?
9. Mapa de alturas por sección: ¿medirlo por defecto en cada sección (solo donde corta) o solo si se pide?
10. ¿Puede pasarme el G-code real y los datos del corte (desplazamiento observado, residuos, cómo se alineó cada sección) para contar los cambios de herramienta y afinar el diagnóstico de precisión?
11. ¿En qué orden empezamos? Propongo v0.12.0 primero: arregla lo que rompió el corte y la profundidad, y es pequeño.

---

## Datos y decisiones del usuario (1 nov, 16:31 y 16:40)

**Su corte.** Proyecto `D:\Downloads\corte placa.adza`:
- Madera de 220 × 390 × 18 mm, 2 secciones de 280 × 200; se cruzan en la franja Y 174–200 y los fiduciales (Ø6) van casi en línea en ella, con 199 mm de separación.
- 4 programas: «fresado pared interna» (T5, fresa plana Ø3, contornos 2D, ZMIN −4,25: no atraviesan), «perforaciones pared interna» (T33, broca Ø3,5, ZMIN −5,25, picoteo de 0,875 mm, 8 agujeros) y sus dos espejos.
- El corte se desplazó **≈ 1 mm a la derecha**.

**Análisis del desplazamiento de 1 mm.**
- Es mucho más que la precisión de la sonda o de los fiduciales (centésimas) y que el error de la alineación por bordes (≈ 0,1 mm).
- Encaja con un **desfase sonda↔fresa de ≈ 1 mm**: palpador algo doblado, sonda descentrada en la pinza o tornillo de ajuste del palpador sin centrar. El descuadre es igual a ese desfase si una sección se alinea por bordes y otra por fiduciales; si todas van por fiduciales, el conjunto se desplaza 2 veces el desfase respecto a los bordes.
- También encaja con haber usado una alineación que no era la de esa colocación (simulada o de otra sección).
- **Faltan estos datos**:
  1. ¿Cómo se alineó cada sección (1a, fiduciales, «reutilizar»)?
  2. ¿El desplazamiento es igual en toda la placa o solo en una sección o en la unión?
  3. ¿Qué residuos mostró?
  4. ¿Se midió el desfase con la prueba del agujero fresado?

**Decisiones.**
- Simulador: estado separado. **No se guarda nada de la simulación** en el proyecto, solo en memoria mientras se usa. Al empezar un ensayo se pregunta cada vez si copiar el estado real o empezar vacío.
- Orden por defecto: por sección. Rediseñar «No mezclar», que no se entendió; por ejemplo, «Estrategia: por sección / una operación en todas las secciones antes de la siguiente».
- Reordenar a mano: permitido con avisos; solo se bloquean los errores críticos.
- Puentes (pestañas de material): pendiente de que el usuario responda tras la aclaración.
- Modo PCB a doble cara: no se toca. Las poses solo mejoran lo que ya hay.
- Desfase sonda↔fresa: calibrarlo automáticamente después de taladrar los fiduciales, midiéndolos con la sonda sin mover la placa, y guardarlo como valor por defecto, sin pedirlo cada vez.
- Fiduciales de ≈ 6 mm.

**Nuevo orden de versiones.**

| Versión | Contenido |
|---|---|
| v0.12.0 | Hecha: orden por operaciones, sin pausa con la misma herramienta, volver a cortar, contacto a 1,2 mm |
| v0.12.1 | Grupos de colocación: programas que se mueven juntos como un sólido; varios grupos, por ejemplo «original» y «espejado» |
| v0.12.2 | Estado real / ensayo, y olvidar lo cortado y las mediciones en Dispositivo |
| v0.12.3 | Desfase sonda↔fresa automático; simulador con desfase, holgura y escala; asistente de diagnóstico |
| v0.12.4 | Plan de corte editable y estrategia (rediseño de «No mezclar») |
| v0.12.5–6 | Poses |
| v0.12.7 | Mapa por pose en las secciones |

---

## Estado (1 nov, tras la v0.12.5) y lo pendiente para seguir

**Hecho y empaquetado**:
- v0.12.0: orden por operaciones, sin pausa con la misma herramienta, volver a cortar, contacto a 1,2 mm.
- v0.12.1: grupos de colocación y profundidad de los fiduciales.
- v0.12.2: estado real / ensayo y «Olvidar».
- v0.12.3: desfase sonda↔fresa y repetibilidad.
- v0.12.4: plan de corte editable.
- v0.12.5: lengüetas.

**Pendiente, en este orden.**

1. **v0.12.6: mapa de alturas en el corte por secciones** (versión simple).
   - En Calibración → Secciones, «Medir el mapa de esta sección»: la zona es la sección ∩ lo que corta lo pendiente de esa sección, y por defecto se aplica «Desactivar los que no están sobre el G-code».
   - El mapa se guarda con la sección, en `Section::heightMap` (un `HeightGrid` en coordenadas de trabajo de esa colocación) y va en el estado de taller (real o de ensayo).
   - `CncPage::loadSectionJob` lo aplica al texto ya transformado igual que `loadProjectJob`: reutilizar la función de correcciones con `HeightGrid`. Se aplica si existe; si no, solo se avisa.
   - El punto de referencia es donde se fija el Z0 en el diálogo de cambio (como ahora).
   - Pruebas: la placa simulada con alabeo en 2 secciones; la Z cortada sigue la superficie (< 0,03 mm).
2. **Lengüetas, mejoras**: quitar o mover lengüetas sueltas en la vista previa (clic en la marca) y ponerlas por contorno.
3. **v0.12.7+: Poses y Bordes** (diseño en el punto 4 de este documento), en pasos pequeños:
   1. Modelo `Pose` + migración (`firstEdges` y `Section::fit` → poses) + selector de pose al cargar una sección, sin cambiar la interfaz de medida.
   2. Pestaña Bordes con modos de esquina y cuatro lados que generan poses.
   3. Quitar «1a» de Secciones (pasa a Bordes).
   4. Selector de pose para el trabajo completo en Dispositivo.

   El modo PCB a doble cara no se toca.
4. **Simulador más realista**: holgura y escala, además del desfase de la sonda que ya está. Opción de repetibilidad «solo toques finos».
