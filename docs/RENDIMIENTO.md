# Rendimiento (v0.9.2)

Revisión de las partes lentas del programa. Medido con una placa sintética grande
(cientos de pistas y pads, ~1500 taladros) en Linux, compilación Release, salvo donde se indica.

## Qué era lento y qué se cambió

| Parte | Causa | Cambio | Antes | Después |
|---|---|---|---|---|
| Visor 2D (Preparar, Operaciones) | Cada repintado volvía a dibujar toda la geometría: al mover el ratón, al hacer zoom o al pasar por encima | La imagen de las capas se dibuja **una vez, en segundo plano**, y se guarda. Al mover o hacer zoom se reutiliza (escalada) y se redibuja nítida al soltar | 260 ms por repintado (capas) y 156 ms (operaciones) | ~20 ms; mover el ratón 0,1 ms |
| Cargar la placa / cambiar material | Se rehacían a la vez las texturas de la simulación | Las texturas se hacen al pintar la vista y **en paralelo** (varios núcleos) | 304 ms | 53 ms |
| Envío del programa (Dispositivo) | La tabla del programa recalculaba el alto de todas las filas en cada línea enviada (crece con el cuadrado del número de líneas) | Filas de alto fijo | 57 000 millones de instrucciones en 3 s de envío | 1 360 millones (unas 40 veces menos) |
| Estado de la máquina (5 veces por segundo) | Se buscaban etiquetas por nombre en toda la ventana | Se guardan al crearlas | 46 % del tiempo de cada actualización | despreciable |
| Reproducción de la simulación | Sombra de las ventanas flotantes (efecto gráfico de Qt que se recalcula en cada fotograma) | Sin sombra (el borde basta) | ~24 % del tiempo de dibujo | 0 |
| Compilación *Debug* | El núcleo (CAM, simulación, Gerber) iba sin optimizar | `ADZA_OPTIMIZE_CORE_IN_DEBUG` (ON): el núcleo se compila con `-O2` también en Debug | Generar 2,2 s · simular 640 ms · cargar trabajo 632 ms | 0,9 s · 324 ms · 265 ms |

## Pantallas bajas (corregido en 0.9.2)

* **Dispositivo** pedía más de 1000 px de alto. En una pantalla de 1080 px, con el panel de
  mensajes, no cabía y Qt encimaba los botones de *Mover* y de *Cero de trabajo*. Ahora:
  * los ceros van en una rejilla 2 × 2 más «Z con sonda»;
  * Desbloquear / Montar sonda / Montar herramienta van en una fila;
  * Estado y Mover, la columna de máquinas y la pestaña Correcciones **se desplazan**
    si no caben, en vez de comprimirse.
* **Operaciones**: el resumen del trabajo también se desplaza.
* Alto mínimo de la ventana: de 1010 px a ~505 px.
* **Panel de mensajes**: ya no se puede arrastrar fuera de la ventana ni dejar flotando, tiene
  una altura mínima y, si se cierra, vuelve con *Ver → Panel de mensajes*. La disposición
  guardada de versiones anteriores se descarta una vez.

## Recomendación

Use la configuración **Release** o **Profile** de Qt Creator para trabajar. *Debug* deja la
interfaz de Qt sin optimizar y es varias veces más lenta.

## Pendiente

* Cambiar entre tema claro y oscuro tarda ~1,7 s (se recalcula la hoja de estilos de todos los controles).
* Arranque ~0,7 s.
