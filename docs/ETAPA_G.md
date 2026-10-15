# Etapa G — Conexión con la CNC (GRBL 1.1)

Desde la versión 0.8.0, la pestaña **Dispositivo** se conecta con la máquina real
por el puerto serie (USB). Con ella se puede mover la máquina, fijar los ceros, medir
con la sonda, hacer la calibración y enviar el G-code generado.

> **Importante:** el código se probó contra un **emulador de GRBL** y contra un
> puerto serie real (un pseudoterminal de Linux con Qt Serial Port). **Todavía no se
> ha probado con la Genmitsu 3020-PRO MAX V2.** La primera vez, siga la lista
> «Primera conexión» de abajo y tenga siempre a mano la parada de emergencia de la
> máquina.

## Requisito: Qt Serial Port

La conexión usa el módulo **Qt Serial Port**, que no viene en la instalación mínima de Qt.

1. Abra el *Qt Maintenance Tool* (`C:\Qt\MaintenanceTool.exe`).
2. Elija *Add or remove components* → *Qt* → *Qt 6.11.x* → **Additional Libraries** → marque
   **Qt Serial Port**.
3. En Qt Creator: *Compilar → Borrar la caché de CMake y volver a configurar* y compile.

Al configurar, CMake escribe `Qt Serial Port encontrado: conexión con la CNC activada`.
Si falta el módulo, el programa compila igual, pero solo ofrece la máquina simulada y
el emulador. La columna Máquinas lo indica.

## Conectar

En **Dispositivo → Máquinas**:

1. Conecte la CNC por USB y enciéndala.
2. Elija el puerto. Los adaptadores habituales de las placas GRBL (CH340, FTDI, Arduino,
   CP210x) aparecen primero. Si no aparece, pulse el botón de actualizar puertos.
3. Pulse **Conectar**. La velocidad es la del perfil de máquina (115200 baudios).

Al conectar, el programa:

* espera el saludo de GRBL (`Grbl 1.1h ['$' for help]`). Las placas que se reinician
  al abrir el puerto saludan a los ~2 s; si no llega, envía un reinicio (Ctrl-X);
* lee los ajustes (`$$`) y los orígenes (`$#`), y los compara con el perfil de
  máquina. Si no coinciden, lo avisa en la consola;
* pide el estado (`?`) cinco veces por segundo: estado, posición, avance, husillo y
  ajustes en marcha.

Si GRBL arranca **bloqueado** (alarma, típico con la búsqueda de origen activada),
se avisa. Con finales de carrera, use **Origen ($H)**; si no, compruebe que nada
estorba y use **Desbloquear ($X)**.

La tarjeta de la máquina real muestra el estado de GRBL. Para volver a la máquina
simulada, haga clic en su tarjeta: la real se desconecta.

**Emulador GRBL (sin máquina)** está siempre en la lista de puertos. Es un GRBL 1.1h
simulado dentro del programa, con el mismo protocolo (búfer de 128 bytes, «ok» al
planificar, retención, reinicio, alarmas, `$$`, sonda), para ensayar sin la CNC.

## Qué se puede hacer conectado

| Función | Cómo funciona con GRBL |
|---|---|
| Mover (rejilla X/Y/Z) | `$J=G91 …` con el paso elegido. Se espera a que termine el movimiento. |
| Casa (centro de la rejilla) | Sube a la altura segura y va a X0 Y0 de trabajo. |
| X0, Y0, XY0, Z0 | `G10 L20 P1 X0…`: cero de trabajo G54 en la posición actual. |
| Z con sonda | Sonda de continuidad (`G38.2`), dos aproximaciones, Z = espesor de la placa de contacto. |
| Calibración (mapa de alturas, fiduciales, bordes) | Las mismas rutinas que con la simulada. Antes de cada medición se pide colocar la sonda. |
| Retener / Reanudar / Reiniciar | `!`, `~` y Ctrl-X. «Reiniciar» con la máquina en marcha primero frena (ver abajo). |
| Ajustes en marcha | Avance y husillo ±10 % o 100 % (órdenes de tiempo real `0x90`–`0x9B`). |
| Origen ($H) | Visible si GRBL tiene la búsqueda de origen activada (`$22=1`). Pide confirmación. |
| Consola | Cualquier orden de GRBL. `?` muestra el informe de estado. Los errores y alarmas salen con su explicación en español. |
| Ajustes de GRBL ($$) | Tabla con la descripción de cada ajuste y el valor del perfil. Se editan con doble clic y se escriben con confirmación. **Copiar al perfil** lleva velocidades, aceleraciones, recorridos y husillo al perfil de máquina. |

## Mover con el teclado (mantener = mover, soltar = parar)

En **Dispositivo → Mover**, el botón **Teclado** activa el movimiento con el teclado y
**Teclas…** (también en *Máquina → Teclas de movimiento…*) permite elegir una tecla para
cada dirección y los avances.

* Por defecto: flechas ← → para X, ↑ ↓ para Y, Re Pág / Av Pág para Z; 600 mm/min en
  X Y y 300 mm/min en Z (nunca más que el máximo del perfil). Con **Mayús** pulsada, al
  25 % para acercarse con precisión.
* Mientras la tecla está pulsada la máquina se mueve. Al soltarla se manda «cancelar
  movimiento manual» (0x85) y GRBL frena al momento. Dos teclas a la vez mueven en
  diagonal. La repetición automática del teclado no cuenta.
* Seguridad:
  * se envían pasos cortos (0,1 s de recorrido) sin ir nunca más de unos 0,3 s por
    delante de la máquina. Si el programa se cuelga o se pierde el cable, la máquina
    se para sola enseguida;
  * se detiene al cambiar de pestaña, al pasar a otra ventana o aplicación, con un
    error de GRBL (p. ej. «error:15», fuera del recorrido), con una alarma o al
    desconectar;
  * no actúa con un programa en curso, fuera de Dispositivo ni mientras se escribe en
    un campo de texto (por ejemplo, la consola);
  * soltar una tecla siempre detiene el movimiento, aunque el foco haya cambiado;
  * el botón **Teclado** empieza desactivado y se recuerda su último estado.
* Funciona igual con la máquina simulada, el emulador y la CNC real.

## Envío del programa

**Enviar…** abre el mismo diálogo que con la máquina simulada (correcciones, avisos y
comprobaciones), con el nombre de la máquina real. Luego:

* Las líneas salen por **conteo de caracteres**: tantas como quepan en el búfer de
  128 bytes de GRBL (se deja un byte de margen). Cada «ok» deja sitio para la
  siguiente. El planificador de la máquina va siempre lleno y el búfer nunca se desborda.
* Un `error:N` o una `ALARM:N` detienen el envío y explican la causa, por ejemplo
  «error:22 (falta el avance (F))» o «ALARM:2 (el movimiento saldría del recorrido…)».
* Un archivo termina cuando GRBL ha confirmado todas las líneas **y** la máquina
  vuelve a estar en reposo. Entonces se abre la ventana de cambio de herramienta, que
  ya mueve la máquina real: subir, acercarse y medir Z con la sonda o con el papel.
* **Pausa** es la retención de avance de GRBL: la máquina frena y se queda quieta.
  **Reanudar** continúa.
* **Detener** primero retiene, espera a que la máquina se detenga del todo (`Hold:0`) y
  solo entonces reinicia GRBL. Así no aparece la `ALARM:3` de «reinicio en movimiento»
  y no se pierde la posición. El husillo se para con el reinicio.
* Si se desconecta el cable o GRBL se reinicia por su cuenta, el envío se detiene y se
  avisa de revisar la posición antes de seguir.
* Con un envío en marcha no se puede cambiar de máquina, desconectar ni salir sin
  confirmar. Al salir se detiene como con «Detener».

La posición que se muestra durante el envío es la que informa GRBL, y el tiempo
transcurrido solo cuenta mientras la máquina trabaja.

## Primera conexión con la máquina (lista recomendada)

1. Sin herramienta montada, conecte y compruebe que el estado es «En reposo» o
   «ALARMA» (bloqueada al arrancar), no «Sin conexión».
2. Abra **Ajustes de GRBL ($$)** y compruebe velocidades (`$110`–`$112`), recorridos
   (`$130`–`$132`) y husillo (`$30`). Si son correctos, pulse **Copiar al perfil**.
3. Mueva con pasos de 1 mm y compruebe el sentido de cada eje: Y+ hacia atrás, X+ a la
   derecha, Z+ hacia arriba.
4. Pruebe **Retener** y **Reanudar** con un movimiento largo (paso de 10 mm).
5. Fije el cero muy por encima del material (Z0 a 10–20 mm del cobre) y envíe el primer
   archivo **en vacío**. Compruebe que el recorrido y las alturas son los esperados.
6. Solo entonces fije el cero real (Z con sonda) y fabrique.

## Arquitectura (para desarrollo)

* `src/core/grbl/GrblProtocol` lee los informes de estado (`MPos`/`WPos`/`WCO`/`FS`/`Ov`/
  `Bf`/`Pn`), clasifica las respuestas y trae los textos en español de los errores
  (1–38) y las alarmas (1–10). También describe los ajustes `$` y limpia las líneas
  de G-code.
* `src/core/grbl/GrblStreamer` hace el envío por conteo de caracteres.
* `src/core/grbl/GrblEmulator` es el emulador de GRBL 1.1h por bytes, sobre la
  máquina virtual (`sim::VirtualCnc`). Se usa en las pruebas y como «Emulador GRBL».
* `src/app/services/GrblLink`:
  * `GrblTransport` tiene dos implementaciones: `SerialTransport` (Qt Serial Port) y
    `EmulatorTransport`;
  * `GrblMachineLink` (implementa `MachineLink`) se encarga de la conexión, el
    sondeo de estado, las órdenes síncronas para la calibración (esperan el «ok» y,
    si mueven, a que la máquina quede en reposo), la parada segura, `$$` y los
    ajustes en marcha.
* `JobSender` envía por conteo de caracteres con GRBL y conserva el envío temporizado
  con la máquina simulada.
* `CalibrationPage` y `ToolChangeDialog` trabajan con cualquier `MachineLink`.

Pruebas: `tests/test_grbl.cpp` (protocolo, envío y emulador) y
`tests/test_grbl_link.cpp`. Esta segunda cubre la conexión, el saludo ausente, un
puerto que no es GRBL, el cable desconectado, el envío con pausa, la parada sin
alarma, la alarma por límites, un error de línea y un puerto serie real (pseudoterminal,
solo en Linux). La prueba de interfaz «Etapa G» conecta Dispositivo con el emulador y
hace el ciclo completo.

## Pendiente

* Probar con la Genmitsu 3020-PRO MAX V2 real (velocidad, saludo, `$10`, finales de carrera).
* Movimiento continuo también con los botones de la rejilla (ahora van por pasos; el continuo es con el teclado).
* Comprobar, antes de enviar, que el trabajo cabe en el recorrido de la máquina con el
  cero actual (cuando hay búsqueda de origen y límites por software).
