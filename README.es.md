# Visualizador projectM y minirreproductor WinTC para Nuclear

[English](README.md) · **Español**

¡Hola! Bienvenido a este proyecto. No soy programador, así que ten en cuenta que he creado este proyecto utilizando Codex, de OpenAI. Me gustó mucho el proyecto xfce-winxp-tc y, al usarlo, quise recuperar el «minirreproductor» de Windows Media Player que teníamos en el Windows XP original. Por eso, empleando Nuclear como reproductor multimedia, junto con GTK y projectM, le pedí ayuda a Codex para hacerlo realidad. ***Puede contener errores***, pero estaré encantado de conocer tus opiniones. ¡Besos y que lo disfrutes!

Este proyecto requiere xfce-winxp-tc, de DoxaSec777 y rozniak, que puedes encontrar en GitHub y en el siguiente enlace: https://github.com/rozniak/xfce-winxp-tc

Tambien comento que yo soy critico del uso de la IA y que hay que darle credito a los programadores detras de todo esto, Pero me ganaron las ganas de tener mi minireproductor de vuelta jajaj =P 

Yo use debian y tengo entendido que si lo quieres para otras distros, lo puedes compilar con el binario...

***Aca empieza lo que codex escribio***

Este proyecto reúne el minirreproductor WinTC, el plugin de Nuclear y el motor de projectM. Puedes instalar los complementos juntos o por separado.

| Complemento | Qué añade | Descarga para Debian 13 x86-64 |
| --- | --- | --- |
| [Visualizador projectM](visualizador/README.md) | Una vista debajo de **Dashboard** con presets, carátula y pantalla completa. Funciona con Nuclear y un motor local. | [Visualizador completo](descargas/visualizador-linux-amd64.tar.gz) · [Solo plugin](descargas/plugin.zip) |
| [Minirreproductor WinTC](minireproductor/README.md) | Controles y progreso en la barra de tareas al minimizar Nuclear. Puede mostrar el visualizador si el motor local está instalado. | [Minirreproductor](descargas/minirreproductor-wintc-linux-amd64.tar.gz) |

Cada guía incluye las dependencias de Debian y los comandos para compilar desde el código fuente.

## Capturas

**Visualizador en Nuclear**. La cola y los controles de reproducción siguen visibles.

![Visualizador projectM en la zona central de Nuclear](capturas/visualizador-nuclear.png)

[Ver otro preset](capturas/visualizador-nuclear-otro-preset.png)

**Minirreproductor en WinTC**. Los controles quedan junto al área de notificación.

![Controles de reproducción en la barra WinTC](capturas/barra-wintc.png)

![Ficha con información de la pista y deslizador de progreso](capturas/ficha-wintc.png)

## Licencia

El código del proyecto se publica bajo la [licencia MIT](LICENSE), con aviso de DalekosG. Las dependencias conservan sus propios avisos. [Visualizador](visualizador/licencias-terceros/README.md) · [Minirreproductor](minireproductor/licencias-terceros/README.md)

Las carátulas, iconos y otros elementos de terceros visibles en las capturas conservan sus derechos de origen.
