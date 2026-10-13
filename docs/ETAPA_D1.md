# Informe de la etapa D1: placa, herramientas, vistas y proyecto

Fecha: 13-oct-2026 · Versión 0.3.0

Requisitos del usuario para esta etapa:

* Herramientas configurables: **fresa en V** (ángulo y diámetro de punta), **fresa recta**, **broca** y **láser** (diámetro del punto).
* Placa de cobre con **espesor ajustable** (normalmente 1,6 mm), de **una o de doble cara**.
* Ver la placa por la cara **superior** y por la **inferior**.
* Vista previa (y en el futuro la simulación) en **3D**.
* Los parámetros `$$` de GRBL se ajustarán desde la propia aplicación: se implementarán con la comunicación serie (Etapa G).

## 1. Cambios

**Núcleo**

* `tools/Tool`: los cuatro tipos de herramienta.
  * Distingue el diámetro nominal del **ancho efectivo**: en la fresa en V es `punta + 2·p·tan(α/2)`, limitado al vástago, y se puede calcular a la inversa (profundidad para un ancho dado). En el láser es el diámetro del punto.
  * Valida la herramienta por sí misma y también frente a la máquina activa (avances, RPM).
  * Incluye una biblioteca inicial con valores marcados como **orientativos**.
* `board/BoardSetup`: una o doble cara; cara de cobre en una cara; eje físico de volteo (que se usará en la Etapa H); espesor; cobre (18/35/70/105 µm); material bruto (dimensiones y posición); margen; «ajustar al diseño».
  * Origen de trabajo: esquina inferior izquierda del material, con Z = 0 en la superficie del cobre.
  * Valida que el diseño quepa en el material y el material en la máquina.

**Servicios**

* `ToolLibraryStore`: biblioteca de herramientas compartida en `tools.json`. Si el archivo está dañado, avisa y no lo sobrescribe sin confirmación.
* `ProjectFile`: el proyecto `.adza` es un ZIP con `project.json` y una copia exacta de cada Gerber/Excellon. Al abrirlo, la geometría se vuelve a calcular desde esas copias, de modo que el proyecto no depende de las rutas originales.
* `ProjectModel`:
  * Guarda la placa y el estado «modificado».
  * Usa como caja del diseño la del contorno de placa, medida por la línea central de la traza: el borde real de la placa.
  * Marca las capas que no se fabrican con la configuración actual (por ejemplo, el cobre superior en una placa de una cara inferior, o las capas internas).

**Interfaz**

* Pestaña Proyecto: panel «Placa y material» con validación en vivo. En la primera importación propone el material alrededor del contorno.
* Previsualización con tres vistas:
  * **Superior**.
  * **Inferior**: espejo horizontal, como se ve la placa desde abajo; el orden de dibujo se invierte.
  * **3D**: placa con su espesor, caras laterales, capas sobre la cara visible, taladros pasantes y ejes en el origen de trabajo. Se maneja con órbita, desplazamiento y zoom.
* El visor 2D dibuja el material, el origen X0 Y0 de trabajo y el área útil de la máquina desde ese origen.
* Las capas que no se fabrican aparecen atenuadas y en cursiva, con el motivo.
* Biblioteca de herramientas (menú Herramientas y pestaña Operaciones):
  * Formulario adaptado a cada tipo.
  * Calculadora de ancho y profundidad para la fresa en V, con la sensibilidad del ancho a un error de Z.
  * Validación frente a la máquina activa.
* Archivo: Nuevo, Abrir, Guardar y Guardar como proyecto. El título indica si hay cambios sin guardar y la aplicación pregunta antes de perderlos. Un `.adza` arrastrado a la ventana se abre.

## 2. Decisiones técnicas

| Decisión | Motivo |
|---|---|
| Vista 3D con `QPainter` y homografías, no OpenGL | Cada capa es plana: su proyección en perspectiva es exactamente una homografía 2D. Funciona en cualquier equipo, sin controladores, y reutiliza las rutas del visor 2D. Para la **simulación de arranque de material** (Etapa E) hará falta un renderizado con profundidad (OpenGL/RHI); la cámara (`OrbitCamera`) ya está separada para reutilizarla. |
| Vista inferior = espejo de pantalla | La vista no debe decidir el volteo físico. El eje de volteo se guarda aparte, en la placa, y lo usará el registro de doble cara (Etapa H). |
| Proyecto con copia de los archivos originales | Reproducibilidad y trazabilidad: la geometría siempre se recalcula desde los datos de origen. |
| Valores iniciales de herramientas «orientativos» | No hay datos de corte medidos en tu máquina; se marcan explícitamente. |

## 3. Pruebas

| Suite | Casos | Aserciones | Resultado |
|---|---|---|---|
| `adza_core_tests` | 50 | 1 197 | ✅ |
| `adza_app_tests` | 8 | 94 | ✅ |
| `adza_ui_tests` | 4 | 49 | ✅ |

Nuevas pruebas:

* Ancho efectivo de la fresa en V y su inversa (30° y 60°), con límites.
* Ancho efectivo de la fresa recta, la broca y el láser.
* La biblioteca inicial es válida para la Genmitsu y tiene identificadores únicos.
* Validación de herramientas mal definidas.
* Material: ajustar al diseño, transformación a coordenadas de trabajo, diseño fuera del material, material mayor que la máquina.
* `tools.json`: ida y vuelta, y archivo dañado.
* `.adza`: ida y vuelta con estilos, función manual y placa, incluso tras borrar los archivos originales.
* Capas que no se fabrican según el tipo de placa.
* Interfaz: crear y guardar un láser; detectar una fresa en V incoherente; cambiar a doble cara y el espesor desde el panel; cambiar de vista (incluida la 3D); guardar y reabrir el proyecto desde la ventana.

Error real encontrado por las pruebas y corregido: el material salía 0,1 mm más ancho porque la caja del contorno incluía el grosor de la línea dibujada.

Pruebas visuales (capturas sin pantalla) con la placa de ejemplo «Ruthie» de gerbv: vistas superior, inferior y 3D, panel de placa y biblioteca de herramientas.

## 4. Limitaciones

* Sigue sin compilarse en Windows/MinGW desde este entorno; hay que confirmarlo en Qt Creator.
* La vista 3D no oculta las capas de la cara opuesta mediante profundidad: dibuja solo las de la cara visible, lo que es correcto para una placa opaca. Tampoco representa todavía el relieve de los cortes.
* Con placas muy grandes, el giro 3D puede ir lento (se desactiva el antialiasing mientras se arrastra).
* El material es un rectángulo; no hay todavía zonas excluidas ni de sujeción.
* El proyecto no guarda aún la copia de las herramientas usadas: llegará con las operaciones (D2).

## 5. Siguiente: Etapa D2

1. Operación de **aislamiento de pistas**: pasadas por desplazamiento con el ancho efectivo de la herramienta, multipasada con solapamiento, detección de zonas donde la herramienta no cabe y validación de la envolvente dentro del material.
2. **Perforación** con asignación de brocas a los diámetros del Excellon y aviso de diámetros sin broca.
3. **Contorneado** exterior con compensación de radio, pasadas por profundidad y pestañas.
4. **Vaciado** de cobre y **grabado láser**.
5. Visualización de trayectorias en 2D y 3D.
