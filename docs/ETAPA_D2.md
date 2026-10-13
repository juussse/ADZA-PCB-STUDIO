# Informe de la etapa D2: operaciones de manufactura y transformaciones del diseño

Fecha: 13-oct-2026 · Versión 0.4.0

## Requisitos del usuario

1. Operaciones de vaciado, contorneado, etc.
2. El **láser** sirve para retirar pintura u otra capa protectora y dejar el cobre al descubierto antes de corroerlo con ácido. **No** sirve para vaporizar el cobre.
3. Distinguir **operaciones de manufactura** de **transformaciones del diseño** (rotar o desplazar el Gerber).
4. La posición del diseño solo es «arbitraria» al empezar la placa. Después, la alineación con la placa real se hará en **Calibración** (registro con la sonda), porque tiene que coincidir con las operaciones anteriores.
5. Las operaciones respetan el **orden en que se crean**, se pueden **reordenar** y un panel muestra el tipo, la herramienta y qué va primero y qué al final.

## 1. Modelo de coordenadas

```
archivo ─(colocación: rotar/desplazar; decisión del usuario al empezar)→ colocado
colocado ─(cara: espejo según el eje de volteo + origen del material)→ trabajo (WCS)
trabajo ─(registro con la sonda, Etapa F)→ máquina
```

* Las **transformaciones del diseño** (`board::DesignPlacement`) cambian la etapa *archivo → colocado*. Se editan en la pestaña Proyecto, en el panel «Transformaciones del diseño»: girar ±90°/180° o un ángulo libre, desplazar, centrar en el material, restablecer y **bloquear**. Con la colocación bloqueada no se puede cambiar; las correcciones posteriores se harán por registro.
* La cara inferior se mecaniza volteando la placa. `machiningTransform` refleja el diseño respecto a la línea media del material según el eje elegido, de modo que el material sigue ocupando el mismo rectángulo. Se aplicará al exportar el G-code (Etapa E) y está probado.
* Las **operaciones** (`cam::OperationGenerator`) trabajan en coordenadas *colocado*. Nunca mueven el diseño.

## 2. Operaciones implementadas

| Operación | Herramientas | Qué hace | Validaciones propias |
|---|---|---|---|
| Aislamiento de pistas | Fresa en V, recta | Contornos a `ancho/2` del cobre, multipasada con solapamiento, en todas las profundidades sin levantar la herramienta | **Zonas donde la herramienta no cabe** entre islas de cobre distintas (quedarían unidas), en rojo |
| Vaciado de cobre | Recta, en V | Anillos concéntricos sobre la región a retirar (contorno o material, menos el cobre y un margen opcional) + **repaso de limpieza** donde los anillos se encuentran | **Material que la herramienta no alcanza** (apertura morfológica), en naranja |
| Perforación | Brocas de la biblioteca + fresa opcional | Asigna a cada agujero la broca más próxima dentro de la tolerancia; fresa en círculo los agujeros mayores y las ranuras; filtra metalizados/no metalizados; profundidad = espesor + exceso | **Agujeros sin broca** (error por diámetro), ranuras sin fresa |
| Contorneado | Fresa recta | Corte por fuera o por dentro de la línea con compensación de radio; recortes interiores antes que el exterior; pasadas por profundidad encadenadas; **pestañas** configurables | Error sin contorno cerrado; aviso sin pestañas (la placa puede soltarse) |
| Láser: exponer para corrosión | Láser | **Relleno**: expone toda la zona a corroer (contorno + rayado en zigzag, ángulo configurable). **Anillos**: solo alrededor del cobre. Opción de polaridad inversa | Nunca invade el cobre (centro del punto a ≥ radio + tolerancia); **zonas sin exponer** más estrechas que el punto, en naranja |

**Validación común** a todas, en `generateOperation`:

* La herramienta es compatible con la operación y es válida para la máquina activa.
* La profundidad no atraviesa la placa en aislamiento ni en vaciado, y avisa si es menor que el espesor del cobre.
* La **envolvente real** (no solo la línea central) queda dentro del material. Si sale, es un error, y la zona se marca en magenta.
* La herramienta no corta más que su longitud útil.
* Estadísticas: longitud de corte, penetraciones, taladros y tiempo estimado (orientativo: sin aceleraciones).

**Margen de seguridad geométrico**: los arcos se aproximan con segmentos. Todas las aproximaciones se hacen del lado seguro: la herramienta y el láser nunca quedan más cerca del cobre que se conserva de lo calculado (se añade la tolerancia de arco, 5 µm).

**Arquitectura extensible**: cada operación es un `OperationGenerator` registrado (`operationRegistry()`), que declara sus herramientas compatibles y si la herramienta es obligatoria. Añadir una operación nueva no requiere tocar el núcleo de validación ni la interfaz de la secuencia.

## 3. Secuencia de fabricación

* El orden de la lista es el orden de ejecución, y el G-code de la Etapa E lo seguirá.
* Las operaciones se pueden **subir, bajar o arrastrar**, duplicar, eliminar y desactivar (una operación desactivada no se ejecuta, pero se conserva).
* El panel muestra el **número de paso**, el tipo (con su color), la **herramienta**, la **cara**, el **estado** (sin generar, generando, generada, generada con avisos, con errores, desactualizada) y el **tiempo estimado**.
* `checkSequence` revisa el orden:
  * contorneado antes de otras operaciones (la placa quedaría suelta);
  * cambios de cara innecesarios (cada uno exige voltear y volver a registrar);
  * láser y fresado de cobre en la misma cara;
  * perforación tras el aislamiento (solo informativo).
* Cualquier cambio en el diseño, la placa, la colocación, la función de una capa o los parámetros marca las trayectorias como **desactualizadas**. Un cálculo en curso cuyo resultado ya no corresponde se descarta.
* La generación se hace en segundo plano, una operación cada vez y en el orden pedido.
* El proyecto `.adza` guarda la secuencia en orden, con una copia de la herramienta de cada operación, y la colocación del diseño (incluido el bloqueo). Las trayectorias no se guardan: se regeneran.

## 4. Pruebas

| Suite | Casos | Aserciones | Resultado |
|---|---|---|---|
| `adza_core_tests` | 61 | 1 468 | ✅ |
| `adza_app_tests` | 10 | 135 | ✅ |
| `adza_ui_tests` | 5 | 84 | ✅ |

Pruebas CAM con resultado conocido:

* Los contornos de aislamiento quedan exactamente a `r` del cobre; multipasada a `r + k·paso`.
* Se detecta la separación de 0,5 mm con una fresa de 0,8 mm y desaparece el aviso con 0,4 mm.
* El ancho de la fresa en V a la profundidad es el correcto.
* El vaciado no toca el cobre, no sale del material y su residuo es exactamente el de las 4 esquinas del material: `4·r²(1−π/4)`.
* La perforación asigna las brocas por tolerancia, informa de los agujeros sin broca y fresa en círculo de radio `R−r` cuando hay fresa; los filtros de metalizado funcionan.
* El contorneado da una caja 32 × 22 para un contorno de 30 × 20 con fresa de 2 mm, en 5 niveles; las pestañas aparecen solo en los 3 niveles inferiores, en una sola penetración. Avisa sin pestañas y da error si la envolvente sale del material o si no hay contorno.
* El láser nunca invade el cobre y cubre el 99 % del área a corroer; el modo anillos genera el número de anillos pedido; rechaza herramientas incompatibles.
* Colocación (rotación + desplazamiento) y transformación de mecanizado para la cara inferior con los dos ejes de volteo.
* Secuencias correctas e incorrectas.
* Contexto CAM con un contorno de KiCad formado por trazos sueltos y con el diseño rotado 90° (taladros incluidos).
* Interfaz: rotar, crear la secuencia, reordenar, comprobar la revisión, generar todo en segundo plano, invalidar al rotar, guardar y reabrir con el orden intacto.

**Rendimiento con una placa real** (Ruthie, 100 × 80 mm):

| Operación | Tiempo de cálculo |
|---|---|
| Aislamiento | 30–140 ms |
| Vaciado de la cara casi vacía (≈ 8 000 mm² con fresa de 0,8 mm) | 0,7 s |
| Láser de relleno | 30–160 ms |
| Contorneado y perforación | < 5 ms |

Problemas encontrados y corregidos durante la etapa:

* **El vaciado tardaba más de 10 minutos.** Desplazar regiones complejas una distancia grande es muy costoso: −10 mm tardaba 24 s. Ahora cada anillo se calcula a partir del anterior con un desplazamiento pequeño y simplificando sus vértices.
* **El vaciado dejaba picos sin cortar** donde se encuentran los anillos. Se añadió la pasada de limpieza y una fórmula exacta para detectarlos.
* **El láser se acercaba al cobre 2 µm** en las esquinas por la aproximación de los arcos. Se añadió el margen de seguridad.
* **Las pasadas por profundidad levantaban la herramienta** entre niveles: 159 min estimados para la perforación. Ahora se encadenan sin retraer: 29 min.

## 5. Limitaciones

* **Todavía no se genera G-code** (Etapa E). Las trayectorias están en coordenadas «colocado»; la transformación a la cara mecanizada ya está implementada y probada.
* Tiempo estimado sin aceleraciones ni velocidades reales de GRBL: orientativo.
* El vaciado usa anillos concéntricos; no hay todavía estrategia de líneas paralelas.
* El láser asume una exposición binaria (con o sin capa); la potencia y el número de pasadas se toman de la herramienta y habrá que ajustarlos con pruebas.
* Las capas de cobre de polaridad negativa (X2) se rechazan para CAM.
* Las operaciones de la cara inferior en placas de una cara se mecanizan con la placa boca arriba (cobre hacia la fresa). El espejo correspondiente se aplica al exportar.

## 6. Siguiente: Etapa E

Postprocesador GRBL 1.1:

* Transformación a la cara y al origen de trabajo.
* Altura segura, cambios de herramienta con pausa (`M0`) y modo láser (`M4` dinámico, `$32`).
* Comentarios con la trazabilidad de la operación, la herramienta y los parámetros.

Además: lector y validador de G-code, y simulación con reproducción y estimación de tiempo realista.
