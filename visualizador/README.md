# Visualizador projectM para Nuclear

Añade **Visualizador** debajo de **Dashboard**. La cola de reproducción y los controles inferiores permanecen accesibles. Con clic derecho puedes cambiar de preset, fijar un favorito, elegir calidad o mostrar solo la carátula. Haz doble clic para alternar la pantalla completa y usa **Esc** para salir.

## Instalar en Debian 13

La referencia de compatibilidad es Nuclear 1.59 en Linux. La descarga completa contiene `plugin/`, `motor/` y el binario del motor para x86-64. Las bibliotecas y los presets se instalan con APT.

```sh
sudo apt install python3 pulseaudio-utils libprojectm3 projectm-data fonts-dejavu-core libegl1 libgl1 libpulse0 libjpeg62-turbo
```

La sesión necesita PulseAudio o PipeWire con compatibilidad PulseAudio (`pipewire-pulse`) y systemd de usuario. Conserva la carpeta extraída en un lugar estable, por ejemplo, dentro de tu carpeta personal.

1. Dentro de la carpeta del visualizador, ejecuta `./motor/setup` para activar el motor local.
2. En Nuclear, abre **Preferences → Plugins → Installed → Add Plugin** y selecciona la carpeta **plugin**. Si descargaste solo `plugin.zip`, descomprímelo primero y selecciona la carpeta que contiene `package.json`.
3. Ejecuta `./motor/setup --address` y pega el resultado en **projectM · Dirección del motor local**, en las preferencias de plugins de Nuclear. Hazlo una vez por instalación. La dirección es privada.
4. Abre **Visualizador** y reproduce una pista en Nuclear.

El motor escucha en `127.0.0.1` y lee la salida de audio de Nuclear mediante su monitor de reproducción. Envía imágenes al plugin en esa misma máquina. La vista funciona sin WinTC. Si también usas el minirreproductor, selecciona **⋯ → projectM** en su ficha.

Si falta el binario o tu arquitectura es otra, compílalo antes del paso 1.

```sh
sudo apt install g++ make pkg-config libprojectm-dev libpulse-dev libjpeg62-turbo-dev libegl-dev libgl-dev
make -C motor
```

Para quitarlo, elimina el plugin desde Nuclear y ejecuta `./motor/setup --stop`.

Si ya tienes instalada la versión de desarrollo con el mismo identificador, quítala desde Nuclear antes de añadir la versión de esta carpeta.
