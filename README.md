<p align="center">
  <img src="docs/logo.png" alt="Mezzanine logo" width="128">
</p>

<h1 align="center">Mezzanine</h1>

<p align="center">
  A glass system monitor that lives above your wallpaper and below your apps.
</p>

![Mezzanine on the desktop](docs/screenshots/hero.png)

A small, see-through system monitor for your Windows desktop.

It sits **on top of your wallpaper but underneath your apps**, like a
mezzanine floor between the two. You see it whenever you look at your
desktop, and it never gets in the way of what you're working on.
It works well with animated wallpapers such as Lively Wallpaper.

It's written in plain C using only what Windows already provides: no
frameworks, no installer, nothing extra running in the background, and it
never connects to the internet.

## What it shows

- **CPU**: how busy your processor is
- **RAM**: how much memory is in use
- **Network**: current download and upload speed, in Mbps (the same unit
  internet plans and speed tests use)
- **Disk space**: used / total for each internal drive (C:, D:, ...)
- **GPU** *(off by default, see below)*: NVIDIA graphics card usage,
  temperature and video memory

Stats update once a second. You choose which extra rows are shown, and the
panel grows or shrinks to fit them. With everything off, it's just CPU and
RAM:

![Compact layout with only CPU and RAM](docs/screenshots/compact.png)

## What it looks like and how it behaves

![Dark, Light and two custom color schemes](docs/screenshots/themes.png)

- Frosted-glass background that blurs whatever is behind it
- Dark, Light, or your own colors (background, accent, see-through amount)
- Smooth rounded corners and crisp text at any size
- Opens where you left it (top-right corner the first time), and can be
  locked in place anywhere
- Stays visible when you press Win+D (Show Desktop)
- Optional "Always on top" mode if you want it above your apps instead
- Hides to the system tray; only one copy can run at a time

## Using it

- **Move it:** drag it anywhere. It opens in the same spot next time.
- **Resize it:** drag an edge or corner. It keeps its proportions, so text
  never gets squashed. "Lock size" stops accidental resizing.
- **Lock it in place:** "Lock position" stops it from being dragged.
  "Lock to top-right corner" snaps it back to the corner and locks it
  there.
- **Hide / show it:** left-click the tray icon.
- **Menu:** right-click the HUD or the tray icon:
  - *Hide to tray / Show HUD*
  - *Always on top*
  - *Lock position*
  - *Lock size*
  - *Lock to top-right corner*
  - *Appearance...*: theme, colors and see-through amount, with a color
    picker. Changes show instantly.
  - *Show*: turn GPU, Network speed and Disk space on or off
  - *Exit*

Everything you change is remembered for next time.

![The Appearance panel with its color picker](docs/screenshots/appearance.png)

*The screenshots show Mezzanine's real drawing output with live readings,
placed on sample wallpapers.*

## Why GPU stats are off by default

Most gaming laptops have two graphics chips: a small power-saving one built
into the processor, and a powerful NVIDIA card for games. When you're not
gaming, Windows **switches the NVIDIA card off completely** to save battery.

To show GPU stats, Mezzanine has to ask the NVIDIA card for its numbers
every couple of seconds. Each question can **wake the card up**, so it may
never get the chance to switch off. The result is a laptop that runs a bit
warmer and loses battery faster, just to display a number.

- **On a desktop PC, or a laptop that's plugged in:** this hardly matters.
  Feel free to turn it on.
- **On a laptop running on battery:** better to leave it off.

Turn it on with right-click → *Show* → *GPU*. It only works with NVIDIA
cards; the numbers come from `nvidia-smi`, a small tool that's installed
with the NVIDIA driver.

## How light is it?

Very. On a typical laptop it uses about 0.2% of one CPU core and roughly
3 MB of memory. Two things keep it that way:

- It **doesn't redraw while it's hidden** behind other windows, which is
  most of the time. It catches up the moment you can see it again.
- Drawing is done efficiently: the expensive smooth-edge math only runs
  on the panel's edges, not on every pixel.

With GPU stats on, the `nvidia-smi` helper adds about 20 MB of memory.

## Building it yourself

You need Windows 10 or 11 and a C compiler (GCC, through MinGW or
MinGW-w64). Then double-click `build.bat`, or run it from the project
folder. The finished program is `build\mezzanine.exe`; just run it.

## Settings file

Your settings are saved as a plain text file:

    %APPDATA%\Mezzanine\settings.ini

You normally never need to open it, but you can edit it by hand.
Colors are written the way web designers write them (`#RRGGBB`):

    X=1489             ; where it sits on screen (top-left corner, in pixels)
    Y=0
    PositionLocked=1   ; 1 = can't be dragged
    Theme=2            ; 0 = Dark, 1 = Light, 2 = Custom
    Background=#1E3A8A ; background color, used when Theme=2
    Accent=#F0C828     ; color of the bars
    Opacity=60         ; how solid the background is, 10-100 (%)
    ShowGpu=0          ; 1 = show GPU stats
    ShowNetwork=1
    ShowDisk=1

Delete the file to reset everything to defaults. If the saved spot is no
longer on any screen (say, a monitor was unplugged), it opens in the
top-right corner instead.

## How it works (a peek under the hood)

- **Staying under your apps:** Windows keeps a stack of windows, front
  to back. Mezzanine places itself just above the desktop (where your
  wallpaper lives) at the bottom of that stack. When Win+D brings the
  desktop to the front, Mezzanine notices and hops on top of it.
- **The glass look:** Windows blurs what's behind the window, and
  Mezzanine draws its own pixels on top, each with its own transparency.
  Text is drawn at 4× size and shrunk down, so it stays smooth.
- **The numbers:** all come straight from Windows itself (CPU time,
  memory status, network adapter counters, drive space), except GPU
  stats, which come from NVIDIA's own tool.

## License

MIT: free to use, change and share, as long as the copyright notice stays.
See [LICENSE](LICENSE).

## Project layout

    src/
        main.c        starts the app, makes sure only one copy runs
        window.c      the HUD window: menu, timers, resizing
        desktop.c     keeps it above the wallpaper and below your apps
        render.c      draws the HUD (panel, text, bars)
        appearance.c  the Appearance panel and color picker
        glass.c       blur and rounded corners
        config.c      saves and loads settings
        tray.c        the tray icon
        cpu.c         CPU usage
        memory.c      RAM usage
        network.c     download / upload speed
        disk.c        drive space
        gpu.c         NVIDIA GPU stats
        app.rc        embeds the icon and app name in the .exe
    include/          matching .h files
    assets/
        hud.ico       the app icon
        make-icon.ps1 redraws the icon (edit its colors here)
    build.bat         builds build\mezzanine.exe
