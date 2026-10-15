# Etapa H — Doble cara: volteo guiado

Versión 0.9.0. Esta etapa completa el flujo de las placas de doble cara: fabricar la cara
superior, voltear la placa, volver a encontrar los fiduciales desde abajo y fabricar
la cara inferior alineada con la superior.

> Probado con la máquina simulada (que pone la placa desplazada y girada a propósito)
> y con pruebas automáticas del núcleo. **Aún no se ha probado con la máquina real.**

## Lo que ya había (etapas D a F)

* Placa de una o doble cara, con el eje físico de volteo (*Preparar → Placa*).
* La geometría de la cara inferior se refleja según ese eje, y la esquina inferior
  izquierda del material vuelve a ser X0 Y0.
* Operaciones por cara y pausas automáticas de volteo.
* Fiduciales pasantes y su medición por cara.
* Alineación por fiduciales (ajuste rígido) aplicada al G-code.

## Lo nuevo

### 0. Dos formas de recuperar la posición

**Soportes fijos (por defecto, con «alineación compartida» activada).** La placa se sujeta
en soportes fijos de la cama por 4 agujeros simétricos y alineados. Al voltearla vuelve
exactamente a la misma posición, así que **el giro y el desplazamiento medidos en la cara
superior se conservan**, sea por los 2 bordes (sonda 3D) o por fiduciales.

* No hace falta medir nada abajo: la cara inferior se regenera con la alineación de la superior.
  Si la superior no tiene alineación medida, la inferior va sin corrección y la posición la
  fijan los soportes.
* **Comprobación opcional:** puede centrar uno o dos fiduciales desde abajo. La ventana dice
  a cuánto quedan de donde los pone la alineación de arriba. Si pasa del límite (0,08 mm los
  anchos, 0,25 mm los finos), la placa no volvió a su sitio y se pide medir de nuevo.
  Esas medidas solo sirven de comprobación: no se guardan como alineación de la cara inferior.
* **La esquina marcada (obligatorio).** Con agujeros simétricos la placa también entra si
  se voltea sobre el otro eje, y ninguna medida lo detecta. Antes de voltear, marque una
  esquina (el círculo verde del dibujo). No se continúa sin confirmar que quedó donde indica
  el dibujo.

**Medir de nuevo desde la cara inferior.** Para cuando la placa no vuelve sola al mismo sitio:

* con fiduciales: el flujo de abajo, que además detecta un volteo sobre el eje equivocado
  si el patrón es asimétrico;
* con el método «bordes»: un botón mide los dos bordes de la cara inferior con la sonda 3D.

Los avisos del envío se adaptan. Con soportes fijos no se exigen fiduciales y solo se
recuerda marcar la esquina. Con «bordes» y sin alineación compartida tampoco se exigen
fiduciales.

### 1. Volteo guiado durante el envío

Cuando termina el último archivo de la cara superior, antes del primero de la inferior,
**Dispositivo** abre la ventana **Voltear la placa**:

* **Dibujo** de la placa antes y después: fiduciales numerados, una esquina marcada
  para ver hacia dónde va, el origen X0 Y0 y la flecha del volteo.
* **Instrucciones** según el eje:
  * Alrededor de Y: «como una página: el borde izquierdo pasa a la derecha».
  * Alrededor de X: «el borde de atrás pasa delante».
  * En los dos casos, la placa vuelve al mismo hueco, contra los mismos topes.
* **Subir a la altura de cambio** (y parar el husillo) antes de tocar la placa.
* **Medidas viejas borradas.** Los fiduciales y el mapa de alturas de la cara inferior
  que hubiera de antes no valen con la placa recién volteada, así que se borran. En la
  máquina simulada se coloca la placa volteada.
* **Tabla de fiduciales** desde la cara inferior: posición prevista, medida y error de
  cada uno.
  * **Ir al previsto**: va a donde debería estar el fiducial (con dos o más medidos, la
    previsión ya tiene en cuenta el ajuste).
  * **Fijar aquí (a ojo)**: con la rejilla de mover y el paso fino, centre la
    herramienta sobre el agujero.
  * **Medir con sonda 3D**: para fiduciales anchos, con la sonda 3D del perfil.
* **Mapa de alturas de la cara inferior**: si está activado, un botón lo mide ahí mismo.
* **Comprobación** al momento: giro, desplazamiento, error máximo y avisos (ver abajo).
* **Continuar con la cara inferior**:
  * Si el ajuste es válido, se activa la alineación por fiduciales (si no lo estaba).
    El trabajo se **vuelve a generar** para que la cara inferior lleve esa alineación.
  * Luego sigue como siempre: la ventana de cambio de herramienta (cero Z, que hay que
    volver a fijar tras voltear) y la lista de seguridad.
* **Detener el trabajo** deja el envío parado antes de la cara inferior.

Con un G-code externo (no del proyecto) se puede medir igual, pero la alineación no se
aplica: se avisa en la consola.

### 2. Comprobaciones del volteo (`calib/DoubleSide`)

* **Volteo sobre el eje equivocado** (crítico): equivale al volteo correcto más un giro de
  180°, así que el ajuste de los fiduciales sale girado unos 180°. No se deja continuar.
* **Fiduciales que no casan**: el error del ajuste supera el límite (0,08 mm los
  anchos, 0,25 mm los finos). Es crítico si pasa de 0,5 mm.
* **Desplazamiento grande** (más de 3 mm) o **placa girada** (más de 2°): son avisos.
  Se corrigen, pero conviene revisar los topes y la sujeción.
* **Solo 2 fiduciales**: se puede seguir, pero sin comprobar el ajuste. Con 1 o
  ninguno no se puede alinear. Solo se continúa sin alinear si el operador lo
  confirma, y por defecto la respuesta es «no».
* **Patrón simétrico**: si los fiduciales coinciden consigo mismos al girar 180°, un
  volteo equivocado no se detectaría. Las posiciones sugeridas son ahora siempre
  asimétricas: con 4, el cuarto va desplazado hacia dentro.

### 3. Avisos al enviar o exportar un trabajo de doble cara

Aparecen en el diálogo **Enviar a la CNC** y al exportar:

* Información: tras la cara superior se pedirá voltear y medir los fiduciales.
* Falta una operación «Fiduciales» en la cara superior: los agujeros no existirán al voltear.
* La operación de fiduciales va después de una operación de la cara inferior.
* No hay 3 o 4 fiduciales definidos.
* La alineación está en «Sin alineación»: la medición tras el volteo no se aplicaría.
* El patrón de fiduciales es simétrico.

## Cómo fabricar una placa de doble cara

1. **Preparar**: placa *Doble cara* y eje de volteo (el que vaya mejor con sus topes).
   Ajuste el material al diseño.
2. **Operaciones → Asistente rápido → Doble cara**. Crea los fiduciales (4, en patrón
   asimétrico), el aislamiento y el taladrado arriba, y el aislamiento y el contorno abajo.
3. **Dispositivo**: cero X Y en la esquina del material y cero Z con la sonda. Si quiere,
   mida el mapa de alturas de la cara superior.
4. **Enviar…**: se fabrica la cara superior, con los fiduciales taladrados.
5. **Voltear la placa**: siga la ventana. Mida al menos 3 fiduciales, revise que no haya
   avisos críticos y pulse **Continuar**.
6. Cero Z de la cara inferior (ventana de cambio de herramienta) y se fabrica la inferior
   alineada.

## Pruebas

* `tests/test_doubleside.cpp`:
  * patrón asimétrico y textos del volteo;
  * comprobación con los dos ejes de volteo: correcto, eje equivocado, un fiducial mal
    medido, 2 y 1 medidos;
  * avisos de planificación.
* Prueba de interfaz «Etapa H», con la máquina simulada (incluye soportes fijos: los
  fiduciales se miden arriba, se comprueban 2 desde abajo y la cara inferior usa la
  alineación de la superior):
  * asistente de doble cara;
  * envío completo con un volteo y cuatro cambios de herramienta;
  * fiduciales centrados donde está de verdad la placa simulada (desplazada 0,6 / −0,45 mm
    y girada 0,5°): el ajuste los encuentra con menos de 0,05 mm de error;
  * la cara inferior se regenera y se envía con la alineación;
  * volteo rechazado: el trabajo se detiene.

## Pendiente

* La medición de los bordes de la cara inferior desde la ventana de volteo no tiene aún una
  prueba de interfaz propia. Las rutinas de bordes están probadas en la Etapa F.

* Probarlo con la máquina real.
* Asistente de doble cara también fuera del envío (por ejemplo, para retomar una placa a medias).
* Detección automática del agujero con la cámara.
