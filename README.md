# dwm-wallpaper

Sets a picture, GIF or video behind the windows on X11, and the same for a login screen and a lock screen.
Made for dwm, which draws no desktop of its own. Written in Python; nothing has to keep running for a still picture.

    dwm-wallpaper desktop ~/wallpapers/sea.jpg
    dwm-wallpaper desktop ~/wallpapers/rain.gif
    dwm-wallpaper desktop FILE --fit contain       whole picture with black bars instead of cropping
    dwm-wallpaper black                            plain black again
    dwm-wallpaper undo                             take back the last change
    dwm-wallpaper status                           what is set and playing
    dwm-wallpaper desktop FILE --powersave         pause a GIF or video while any window is open

- A still picture is given to the X server, and the program ends.
- A GIF or video is played by mpv. It pauses while other windows cover it completely.
- With `--powersave` it pauses as soon as a program window is shown on it, and plays again on an empty desktop
  (in dwm: a tag without windows). Panels, docks, notifications and menus such as dmenu do not count. With more than
  one monitor, a window on any of them pauses it. The setting stays for the next wallpapers until
  `dwm-wallpaper desktop --no-powersave`.
- A GIF is converted to a video once, in `~/.cache/dwm-wallpaper`, so that the graphics card can play it.
- A video larger than the screen (up to 3 minutes, not HDR) is scaled down to it once, in the background and in the same
  folder. It plays meanwhile, and goes on with the copy. Each picture is drawn once; only clips whose rate does not fit
  the screen, such as 24 or 50 fps on 60 Hz, are smoothed at every refresh. On a laptop with a 1920x1200 screen the two
  took a 4K video from 3.8 W to 1.4 W.
- Every monitor gets the picture.

## Install

Needs X11, Python 3.11 or newer, Pillow, mpv and ffmpeg. On Devuan and Debian:

    sudo apt install gcc make libx11-dev libxext-dev libxrender-dev python3-pil mpv ffmpeg x11-xserver-utils
    make
    sudo make install

This puts `dwm-wallpaper`, its bash completion and `xwinwrap` in `/usr/local`. To remove them: `sudo make uninstall`.

Show the chosen wallpaper at every login by adding this line to `~/.xinitrc`, before the line that starts dwm:

    dwm-wallpaper start &

The first picture of the wallpaper is kept in `~/.cache/dwm-wallpaper`, ready for the X server. It is on the screen after
about 0.1 s, and a GIF or video goes on from it as soon as mpv is up.

## Login and lock screen

This part is optional; the desktop needs none of it. `login` and `lock` only make the picture: a blurred and darkened
PNG the size of the main monitor, in these files:

    /usr/local/share/login-screen/background.png
    /usr/local/share/lock-screen/background.png

Make the two folders yours once, so that this needs no root:

    sudo install -d -o "$USER" /usr/local/share/login-screen /usr/local/share/lock-screen

    dwm-wallpaper login FILE
    dwm-wallpaper lock FILE --blur 8 --dim 40      blur 0 to 50, dim 0 to 100
    dwm-wallpaper login                            use the desktop wallpaper
    dwm-wallpaper all FILE                         desktop, login and lock
    dwm-wallpaper blur 4                           change both, keep the pictures
    dwm-wallpaper preview lock                     look at it full screen; any key or click closes it

Then point your login screen or locker to the file once. It reads the file every time it starts, so later changes
need nothing more. The files stay readable for everyone, also for a login screen that runs as its own user.

| Program | Setting |
| --- | --- |
| i3lock, i3lock-color | `i3lock -i /usr/local/share/lock-screen/background.png` |
| LightDM GTK greeter | `background=/usr/local/share/login-screen/background.png` under `[greeter]` in `/etc/lightdm/lightdm-gtk-greeter.conf` |
| LightDM slick-greeter | `background=/usr/local/share/login-screen/background.png` under `[Greeter]` in `/etc/lightdm/slick-greeter.conf` |
| SDDM, Breeze theme | `background=/usr/local/share/login-screen/background.png` under `[General]` in `/usr/share/sddm/themes/breeze/theme.conf.user` |

A locker without a picture option, such as slock, cannot show it.

A GIF or video moves only on the login and lock screen of
[devuan-config](https://github.com/KaiserGcmn/devuan-config): the frames are stored inside the PNG file, where other
programs skip them and show the first picture. `preview` shows that login screen when it is installed, and otherwise
the picture alone, as other programs show it.

## xwinwrap

`xwinwrap/` is [xwinwrap 0.9](https://github.com/mmhobi7/xwinwrap) with two more options: `-pause-hidden SOCKET` tells
mpv to pause while windows cover the wallpaper completely, and `-pause-windows` also while a window from the window
manager's `_NET_CLIENT_LIST` is shown on it. The first commit has the original file, so `git diff` shows the change.

With a compositor such as picom the wallpaper never counts as covered, and the video keeps playing. `--powersave` looks
at the window list instead, which a compositor does not change.

## Licence

MIT (`LICENSE`). xwinwrap has its own licence at the top of `xwinwrap/xwinwrap.c`.
