# Minirreproductor de Nuclear para WinTC

Al minimizar Nuclear, la barra muestra los controles junto al área de notificación. Pasa el puntero por el minirreproductor para ver la pista y arrastra el deslizador para cambiar de posición. El menú **⋯** permite elegir entre **Información**, **Carátula** y, si está instalado el motor local, **projectM**. El botón del extremo derecho restaura la ventana de Nuclear.

## Instalar en Debian 13

Requiere WinTC con `wintc-taskband`, una sesión Linux X11, systemd de usuario y Nuclear con su interfaz MPRIS activa. La referencia de compatibilidad es WinTC Build 901. La descarga incluye el módulo para x86-64.

```sh
sudo apt install wmctrl libgtk-3-0t64 libwnck-3-0 libsoup-3.0-0
```

Desde la carpeta del minirreproductor y dentro de la sesión gráfica, ejecuta

```sh
./run --replace
```

El lanzador reinicia la barra para cargar el módulo. Para volver a la barra normal, ejecuta `./run --restore`. El comando `./run --replace` se ejecuta de nuevo en cada sesión en la que quieras usarlo.

Si falta el módulo o tu arquitectura es otra, compílalo antes de ejecutar el lanzador.

```sh
sudo apt install gcc make pkg-config libgtk-3-dev libwnck-3-dev libsoup-3.0-dev
make
```
