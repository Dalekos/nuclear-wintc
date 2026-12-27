# projectM Visualizer and WinTC Mini Player for Nuclear

**English** · [Español](README.es.md)

Hi! welcome to this project, i'm not a programmer so you must understand that this project i made it with Codex from OpenAI. I really liked the xfce-winxp-tc project and since i have it i wanted back the windows media player minireproductor that we has in original windows xp. So using Nuclear as media player and using GTK and projectM i ask codex for help to make it real. ***IT CAN BE BUGGY*** but i'll be glad to read your opinions. Kisses and enjoy!

This project needs xfce-winxp-tc from DoxaSec777 and rozniak that you can find in github and in the next link (https://github.com/rozniak/xfce-winxp-tc)

I used Debian, but if you wanted i understand that you can compile from the binare

***Here start all that codex wrote***

This project brings together a WinTC taskbar mini player, a Nuclear plugin, and a local projectM engine. You can install either add-on on its own or use both together.

| Add-on | What it adds | Download for Debian 13 x86-64 |
| --- | --- | --- |
| [projectM Visualizer](#install-the-visualizer) | A view below **Dashboard** with preset selection, cover art, and a fullscreen mode. It runs in Nuclear with a local engine. | [Full visualizer](descargas/visualizador-linux-amd64.tar.gz) · [Plugin only](descargas/plugin.zip) |
| [WinTC Mini Player](#install-the-mini-player) | Playback controls and a seek bar in the taskbar when Nuclear is minimized. Its pop-up can also show projectM when the local engine is installed. | [Mini player](descargas/minirreproductor-wintc-linux-amd64.tar.gz) |

## Install the visualizer

The reference version is Nuclear 1.59 on Linux. You'll need PulseAudio or PipeWire with PulseAudio compatibility (`pipewire-pulse`), plus a systemd user session.

```sh
sudo apt install python3 pulseaudio-utils libprojectm3 projectm-data fonts-dejavu-core libegl1 libgl1 libpulse0 libjpeg62-turbo
```

1. Extract the full visualizer download to a permanent location and run `./motor/setup` from the extracted directory.
2. In Nuclear, go to **Preferences → Plugins → Installed → Add Plugin** and select the extracted **plugin** folder.
3. Run `./motor/setup --address` and paste the result into **projectM · Dirección del motor local** in Nuclear's plugin preferences. Keep this address private.
4. Open **Visualizador** and play a track. Right-click for presets and display options. Double-click to enter or leave fullscreen.

See the [detailed visualizer guide in Spanish](visualizador/README.md) for build and removal instructions.

## Install the mini player

You’ll need WinTC with `wintc-taskband`, an X11 desktop session, systemd user services, and Nuclear with MPRIS enabled. The reference version is WinTC Build 901.

```sh
sudo apt install wmctrl libgtk-3-0t64 libwnck-3-0 libsoup-3.0-0
```

Extract the mini player and run `./run --replace` from the extracted directory in your graphical session. Minimize Nuclear to see the mini player. Hover over the controls to open the pop-up, then use **⋯** to switch views. Run `./run --restore` to return to the standard taskbar.

See the [detailed mini player guide in Spanish](minireproductor/README.md) for build instructions.

## Screenshots

**Visualizer in Nuclear**. The queue and playback controls stay visible.

![projectM visualizer in Nuclear's main pane](capturas/visualizador-nuclear.png)

[See another preset](capturas/visualizador-nuclear-otro-preset.png)

**Mini player in WinTC**. The controls sit beside the notification area.

![Playback controls in the WinTC taskbar](capturas/barra-wintc.png)

![Pop-up with track information and a seek bar](capturas/ficha-wintc.png)

## License

The project's code is released under the [MIT license](LICENSE), with a copyright notice for DalekosG. Dependencies retain their own notices. [Visualizer notices](visualizador/licencias-terceros/README.md) · [Mini player notices](minireproductor/licencias-terceros/README.md)

Third-party cover art, icons, and other elements shown in screenshots remain subject to their respective rights.
