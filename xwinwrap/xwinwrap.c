/*
 * Copyright © 2005 Novell, Inc.
 *
 * Permission to use, copy, modify, distribute, and sell this software
 * and its documentation for any purpose is hereby granted without
 * fee, provided that the above copyright notice appear in all copies
 * and that both that copyright notice and this permission notice
 * appear in supporting documentation, and that the name of
 * Novell, Inc. not be used in advertising or publicity pertaining to
 * distribution of the software without specific, written prior permission.
 * Novell, Inc. makes no representations about the suitability of this
 * software for any purpose. It is provided "as is" without express or
 * implied warranty.
 *
 * NOVELL, INC. DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE,
 * INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN
 * NO EVENT SHALL NOVELL, INC. BE LIABLE FOR ANY SPECIAL, INDIRECT OR
 * CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS
 * OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT,
 * NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION
 * WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * Author: David Reveman <davidr@novell.com>
 */

/*
 * Modified by: Shantanu Goel
 * Tech Blog: http://tech.shantanugoel.com
 * Blog: http://blog.shantanugoel.com
 * Home Page: http://tech.shantanugoel.com/projects/linux/shantz-xwinwrap
 *
 * Changelog:
 * 15-Jan-09:   1. Fixed the bug where XFetchName returning a NULL for "name"
 *                 resulted in a crash.
 *              2. Provided an option to specify the desktop window name.
 *              3. Added debug messages
 *
 * 24-Aug-08:   1. Fixed the geometry option (-g) so that it works
 *              2. Added override option (-ov), for seamless integration with
 *                 desktop like a background in non-fullscreen modes
 *              3. Added shape option (-sh), to create non-rectangular windows.
 *                 Currently supporting circlular and triangular windows
 */

/*
 * Picked up by Aaahh, https://github.com/Aaahh/xwinwrap
 */

/*
 * Changed for dwm-wallpaper, 2026-12-17, from
 * https://github.com/mmhobi7/xwinwrap (0.9):
 * -pause-hidden SOCKET pauses mpv while windows cover the wallpaper completely.
 * 2026-12-18: -pause-windows pauses it as well while any program window is shown.
 * 2026-12-29: with -pause-hidden mpv's window has its full size from the start; a
 * part of the first picture flashed up in the corner.
 */

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xproto.h>

#include <X11/extensions/shape.h>
#include <X11/extensions/Xrender.h>

#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/types.h>

#define WIDTH 512
#define HEIGHT 384

#define OPAQUE 0xffffffff

#define NAME "xwinwrap"
#define VERSION "0.9"

#define ATOM(a) XInternAtom(display, #a, False)

Display *display = NULL;
int display_width;
int display_height;
int screen;

typedef enum {
  SHAPE_RECT = 0,
  SHAPE_CIRCLE,
  SHAPE_TRIG,
} win_shape;

struct window {
  Window root, window, desktop;
  Drawable drawable;
  Visual *visual;
  Colormap colourmap;

  unsigned int width;
  unsigned int height;
  int x;
  int y;
} window;

bool debug = false;

static pid_t pid = 0;

static char **childArgv = 0;
static int nChildArgv = 0;

static int addArguments(char **argv, int n) {
  char **newArgv;
  int i;

  newArgv = realloc(childArgv, sizeof(char *) * (nChildArgv + n));
  if (!newArgv)
    return 0;

  for (i = 0; i < n; i++)
    newArgv[nChildArgv + i] = argv[i];

  childArgv = newArgv;
  nChildArgv += n;

  return n;
}

static void setWindowOpacity(unsigned int opacity) {
  CARD32 o;

  o = opacity;

  XChangeProperty(display, window.window, ATOM(_NET_WM_WINDOW_OPACITY),
                  XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&o, 1);
}

static void init_x11() {
  display = XOpenDisplay(NULL);
  if (!display) {
    fprintf(stderr, NAME ": Error: couldn't open display\n");
    return;
  }
  screen = DefaultScreen(display);
  display_width = DisplayWidth(display, screen);
  display_height = DisplayHeight(display, screen);
}

static int get_argb_visual(Visual **visual, int *depth) {
  XVisualInfo visual_template;
  XVisualInfo *visual_list;
  int nxvisuals = 0, i;

  visual_template.screen = screen;
  visual_list =
      XGetVisualInfo(display, VisualScreenMask, &visual_template, &nxvisuals);
  for (i = 0; i < nxvisuals; i++) {
    if (visual_list[i].depth == 32 && (visual_list[i].red_mask == 0xff0000 &&
                                       visual_list[i].green_mask == 0x00ff00 &&
                                       visual_list[i].blue_mask == 0x0000ff)) {
      *visual = visual_list[i].visual;
      *depth = visual_list[i].depth;
      if (debug)
        fprintf(stderr, "Found ARGB Visual\n");
      XFree(visual_list);
      return 1;
    }
  }
  if (debug)
    fprintf(stderr, "No ARGB Visual found");
  XFree(visual_list);
  return 0;
}

static void sigHandler(int sig) { kill(pid, sig); }

/* The mpv IPC socket given with -pause-hidden, or NULL. */
static const char *pauseSocket = NULL;

static bool validSocket(const char *path) {
  return path[0] == '/' &&
         strlen(path) < sizeof(((struct sockaddr_un *)0)->sun_path);
}

/* Ask mpv to pause or to play. False if it did not accept: it may still be
 * starting, and the caller tries again. */
static bool setPaused(bool pause) {
  struct sockaddr_un address = {.sun_family = AF_UNIX};
  struct timeval patience = {.tv_sec = 1};
  const char *command =
      pause ? "{\"command\":[\"set_property\",\"pause\",true],\"request_id\":1}\n"
            : "{\"command\":[\"set_property\",\"pause\",false],\"request_id\":1}\n";
  bool accepted = false;
  FILE *replies;
  char *line = NULL;
  size_t size = 0;
  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

  if (fd < 0)
    return false;
  strcpy(address.sun_path, pauseSocket); /* validSocket() checked the length */
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof(patience));
  if (connect(fd, (struct sockaddr *)&address, sizeof(address)) != 0 ||
      send(fd, command, strlen(command), MSG_NOSIGNAL) !=
          (ssize_t)strlen(command) ||
      !(replies = fdopen(fd, "r"))) {
    close(fd);
    return false;
  }
  while (getline(&line, &size, replies) > 0) {
    if (strstr(line, "\"request_id\":1")) {
      accepted = strstr(line, "\"error\":\"success\"") != NULL;
      /* Read on until mpv closes the connection. Closing first would leave it
       * writing events to a dead socket, which it reports as an error. */
      shutdown(fd, SHUT_WR);
    }
  }
  free(line);
  fclose(replies);
  if (debug)
    fprintf(stderr, NAME ": mpv pause=%d accepted=%d\n", pause, accepted);
  return accepted;
}

/* -pause-windows: pause also while a program window is shown on a part of the
 * wallpaper, not only while windows cover it completely. */
static bool pauseWindows = false;
static Atom clientListAtom, typeAtom, stateAtom, hiddenAtom, ignoredTypes[3];

static void internAtoms(void) {
  clientListAtom = ATOM(_NET_CLIENT_LIST);
  typeAtom = ATOM(_NET_WM_WINDOW_TYPE);
  stateAtom = ATOM(_NET_WM_STATE);
  hiddenAtom = ATOM(_NET_WM_STATE_HIDDEN);
  ignoredTypes[0] = ATOM(_NET_WM_WINDOW_TYPE_DESKTOP);
  ignoredTypes[1] = ATOM(_NET_WM_WINDOW_TYPE_DOCK);
  ignoredTypes[2] = ATOM(_NET_WM_WINDOW_TYPE_NOTIFICATION);
}

/* A window can be gone by the time it is looked at: that is no reason to end. */
static int ignoreError(Display *d, XErrorEvent *error) {
  (void)d;
  if (debug)
    fprintf(stderr, NAME ": X error %d ignored\n", error->error_code);
  return 0;
}

/* A property that lists windows or atoms, or NULL. Free it with XFree. */
static unsigned long *listProperty(Window w, Atom name, Atom type,
                                   unsigned long *count) {
  Atom actual = None;
  int format = 0;
  unsigned long rest;
  unsigned char *data = NULL;

  if (XGetWindowProperty(display, w, name, 0, 4096, False, type, &actual,
                         &format, count, &rest, &data) != Success ||
      actual != type || format != 32) {
    if (data)
      XFree(data);
    *count = 0;
    return NULL;
  }
  return (unsigned long *)data;
}

static bool hasAtom(Window w, Atom name, const Atom *wanted, int n) {
  unsigned long count, i;
  unsigned long *atoms = listProperty(w, name, XA_ATOM, &count);
  bool found = false;

  for (i = 0; i < count && !found; i++)
    for (int k = 0; k < n; k++)
      found = found || atoms[i] == wanted[k];
  if (atoms)
    XFree(atoms);
  return found;
}

/* True while a program window is shown over a part of the wallpaper. The
 * programs are the window manager's _NET_CLIENT_LIST, without panels, desktop
 * windows, notifications and minimized windows. A window manager without that
 * list: every shown window it handles (override-redirect ones are not). */
static bool windowsShown(Window own) {
  Window root = DefaultRootWindow(display), back, parent, child, *list;
  XWindowAttributes area, a;
  unsigned long count = 0;
  unsigned int children = 0;
  int ax, ay, x, y;
  bool shown = false;

  list = (Window *)listProperty(root, clientListAtom, XA_WINDOW, &count);
  bool managed = list != NULL;

  if (!managed && XQueryTree(display, root, &back, &parent, &list, &children))
    count = children;
  if (XGetWindowAttributes(display, own, &area) &&
      XTranslateCoordinates(display, own, root, 0, 0, &ax, &ay, &child)) {
    for (unsigned long i = 0; i < count && !shown; i++) {
      Window w = list[i];

      if (w == own || !XGetWindowAttributes(display, w, &a) ||
          a.map_state != IsViewable)
        continue;
      if (managed ? hasAtom(w, typeAtom, ignoredTypes, 3) ||
                        hasAtom(w, stateAtom, &hiddenAtom, 1)
                  : a.override_redirect)
        continue;
      if (XTranslateCoordinates(display, w, root, 0, 0, &x, &y, &child))
        shown = x < ax + area.width && ax < x + a.width &&
                y < ay + area.height && ay < y + a.height;
    }
  }
  if (list)
    XFree(list);
  return shown;
}

/* Wait for the command to end. Meanwhile pause mpv when other windows cover the
 * wallpaper completely (with -pause-windows: when a program window is shown on
 * it), and let it play again as soon as that ends. Sleeps between events;
 * signals is a signalfd for SIGCHLD, SIGTERM, SIGINT. */
static int waitAndPause(int signals, Window own) {
  struct pollfd fds[2] = {{.fd = ConnectionNumber(display), .events = POLLIN},
                          {.fd = signals, .events = POLLIN}};
  struct signalfd_siginfo info;
  bool covered = false, windows = false, paused = false;
  bool dirty = pauseWindows; /* the windows have to be looked at again */
  int status = 0, delay = 200;

  for (;;) {
    while (XPending(display)) {
      XEvent event;

      XNextEvent(display, &event);
      switch (event.type) {
      case VisibilityNotify:
        if (debug)
          fprintf(stderr, NAME ": visibility state=%d\n",
                  event.xvisibility.state);
        covered = event.xvisibility.state == VisibilityFullyObscured;
        delay = 200; /* a window that only passes by changes nothing */
        break;
      case PropertyNotify: /* the root window's, with -pause-windows */
        dirty = dirty || event.xproperty.atom == clientListAtom;
        break;
      case CreateNotify:
        /* mpv makes its window with 320x200 and enlarges it just before it draws:
         * too late for the first picture, which then has the small size. */
        if (event.xcreatewindow.parent == own)
          XResizeWindow(display, event.xcreatewindow.window, window.width,
                        window.height);
        break;
      case MapNotify:
      case UnmapNotify:
      case ConfigureNotify:
      case DestroyNotify:
      case ReparentNotify:
        dirty = pauseWindows;
        break;
      }
    }
    bool hidden = covered || windows;

    if (!dirty && !hidden && paused && setPaused(false))
      paused = false;
    /* While windows move, look at them once they have stopped for 50 ms. */
    int ready = poll(fds, 2, dirty ? 50 : hidden == paused ? -1 : delay);

    if (ready == 0 && dirty) {
      dirty = false;
      if (windowsShown(own) != windows) {
        windows = !windows;
        delay = 200;
        if (debug)
          fprintf(stderr, NAME ": program windows shown=%d\n", windows);
      }
      continue;
    }
    if (ready == 0) {
      if (setPaused(hidden))
        paused = hidden;
      else
        delay = 1000;
    }
    if (ready > 0 && fds[1].revents &&
        read(signals, &info, sizeof(info)) == sizeof(info)) {
      if (info.ssi_signo != SIGCHLD)
        kill(pid, info.ssi_signo);
      else if (waitpid(pid, &status, WNOHANG) == pid)
        return status;
    }
  }
}

static void usage(void) {
  fprintf(stderr, "%s v%s \n", NAME, VERSION);
  fprintf(stderr, "\nUsage: %s [-g {w}x{h}+{x}+{y}] [-ni] [-argb] [-fdt]\n \
               [-fs] [-un] [-s] [-st] [-sp] [-a] [-b] [-nf] [-o OPACITY]\n \
               [-sh SHAPE] [-ov] [-ovr] [-d] [-debug] [-pause-hidden SOCKET]\n \
               [-pause-windows] -- COMMAND ARG1...\n",
          NAME);
  fprintf(stderr, "Options:\n \
            -g      - Specify Geometry (w=width, h=height, x=x-coord,\n \
                      y=y-coord. ex: -g 640x480+100+100)\n \
            -ni     - Ignore Input\n \
            -argb   - RGB\n \
            -fdt    - Force WID window a desktop type window\n \
            -fs     - Full Screen\n \
            -un     - Undecorated\n \
            -s      - Sticky\n \
            -st     - Skip Taskbar\n \
            -sp     - Skip Pager\n \
            -a      - Above\n \
            -b      - Below\n \
            -nf     - No Focus\n \
            -o      - Opacity value between 0 to 1 (ex: -o 0.20)\n \
            -sh     - Shape of window (choose between rectangle, circle or\n \
                      triangle. Default is rectangle)\n \
            -ov     - Set override_redirect flag (For seamless desktop\n \
                      background integration in non-fullscreenmode) (can cause\n \
                      artifacts on some environments)\n \
            -ovr    - Set override_redirect flag on root window (For seamless\n \
                      desktop background integration in fullscreenmode)\n \
            -d      - Daemonize\n \
            -debug  - Enable debug messages\n \
            -pause-hidden - Pause mpv while windows cover the wallpaper\n \
                      completely. SOCKET is its --input-ipc-server\n \
            -pause-windows - With -pause-hidden: pause as well while any\n \
                      program window is shown on the wallpaper\n");
}

static Window find_subwindow(Window win, int w, int h) {
  unsigned int i, j;
  Window troot, parent, *children;
  unsigned int n;

  /* search subwindows with same size as display or work area */

  for (i = 0; i < 10; i++) {
    XQueryTree(display, win, &troot, &parent, &children, &n);

    for (j = 0; j < n; j++) {
      XWindowAttributes attrs;

      if (XGetWindowAttributes(display, children[j], &attrs)) {
        /* Window must be mapped and same size as display or
         * work space */
        if (attrs.map_state != 0 &&
            ((attrs.width == display_width && attrs.height == display_height) ||
             (attrs.width == w && attrs.height == h))) {
          win = children[j];
          break;
        }
      }
    }

    XFree(children);
    if (j == n) {
      break;
    }
  }

  return win;
}

static Window find_desktop_window(Window *p_root, Window *p_desktop) {
  Atom type;
  int format, i;
  unsigned long nitems, bytes;
  unsigned int n;
  Window root = RootWindow(display, screen);
  Window win = root;
  Window troot, parent, *children;
  unsigned char *buf = NULL;

  if (!p_root || !p_desktop) {
    return 0;
  }

  /* some window managers set __SWM_VROOT to some child of root window */

  XQueryTree(display, root, &troot, &parent, &children, &n);
  for (i = 0; i < (int)n; i++) {
    if (XGetWindowProperty(display, children[i], ATOM(__SWM_VROOT), 0, 1, False,
                           XA_WINDOW, &type, &format, &nitems, &bytes,
                           &buf) == Success &&
        type == XA_WINDOW) {
      win = *(Window *)buf;
      XFree(buf);
      XFree(children);
      if (debug) {
        fprintf(stderr,
                NAME ": desktop window (%lx) found from __SWM_VROOT property\n",
                win);
      }
      fflush(stderr);
      *p_root = win;
      *p_desktop = win;
      return win;
    }

    if (buf) {
      XFree(buf);
      buf = 0;
    }
  }
  XFree(children);

  /* get subwindows from root */
  win = find_subwindow(root, -1, -1);

  display_width = DisplayWidth(display, screen);
  display_height = DisplayHeight(display, screen);

  win = find_subwindow(win, display_width, display_height);

  if (buf) {
    XFree(buf);
    buf = 0;
  }

  if (win != root && debug) {
    fprintf(stderr,
            NAME ": desktop window (%lx) is subwindow of root window (%lx)\n",
            win, root);
  } else if (debug) {
    fprintf(stderr, NAME ": desktop window (%lx) is root window\n", win);
  }

  fflush(stderr);

  *p_root = root;
  *p_desktop = win;

  return win;
}

int main(int argc, char **argv) {
  char widArg[256];
  char *widArgv[] = {widArg};
  char *endArg = NULL;
  int status = 0;
  unsigned int opacity = OPAQUE;

  int i;
  bool have_argb_visual = false;
  bool noInput = false;
  bool argb = false;
  bool set_desktop_type = false;
  bool fullscreen = false;
  bool noFocus = false;
  bool override = false;
  bool overrideroot = false;
  bool undecorated = false;
  bool sticky = false;
  bool below = false;
  bool above = false;
  bool skip_taskbar = false;
  bool skip_pager = false;
  bool daemonize = false;

  win_shape shape = SHAPE_RECT;
  Pixmap mask;
  GC mask_gc;
  XGCValues xgcv;

  window.width = WIDTH;
  window.height = HEIGHT;

  for (i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-g") == 0) {
      if (++i < argc)
        XParseGeometry(argv[i], &window.x, &window.y, &window.width,
                       &window.height);
    } else if (strcmp(argv[i], "-ni") == 0) {
      noInput = 1;
    } else if (strcmp(argv[i], "-argb") == 0) {
      argb = true;
    } else if (strcmp(argv[i], "-fdt") == 0) {
      set_desktop_type = true;
    } else if (strcmp(argv[i], "-fs") == 0) {
      fullscreen = 1;
    } else if (strcmp(argv[i], "-un") == 0) {
      undecorated = true;
    } else if (strcmp(argv[i], "-s") == 0) {
      sticky = true;
    } else if (strcmp(argv[i], "-st") == 0) {
      skip_taskbar = true;
    } else if (strcmp(argv[i], "-sp") == 0) {
      skip_pager = true;
    } else if (strcmp(argv[i], "-a") == 0) {
      above = true;
    } else if (strcmp(argv[i], "-b") == 0) {
      below = true;
    } else if (strcmp(argv[i], "-nf") == 0) {
      noFocus = 1;
    } else if (strcmp(argv[i], "-o") == 0) {
      if (++i < argc)
        opacity = (unsigned int)(atof(argv[i]) * OPAQUE);
    } else if (strcmp(argv[i], "-sh") == 0) {
      if (++i < argc) {
        if (strcasecmp(argv[i], "circle") == 0) {
          shape = SHAPE_CIRCLE;
        } else if (strcasecmp(argv[i], "triangle") == 0) {
          shape = SHAPE_TRIG;
        }
      }
    } else if (strcmp(argv[i], "-ov") == 0) {
      override = true;
    } else if (strcmp(argv[i], "-ovr") == 0) {
      overrideroot = true;
    } else if (strcmp(argv[i], "-debug") == 0) {
      debug = true;
    } else if (strcmp(argv[i], "-d") == 0) {
      daemonize = true;
    } else if (strcmp(argv[i], "-pause-hidden") == 0) {
      if (++i >= argc || !validSocket(argv[i])) {
        fprintf(stderr,
                NAME ": -pause-hidden needs the absolute path of a socket\n");
        return 1;
      }
      pauseSocket = argv[i];
    } else if (strcmp(argv[i], "-pause-windows") == 0) {
      pauseWindows = true;
    } else if (strcmp(argv[i], "--") == 0) {
      break;
    } else {
      usage();
      return 1;
    }
  }
  if (pauseWindows && !pauseSocket) {
    fprintf(stderr, NAME ": -pause-windows goes with -pause-hidden SOCKET\n");
    return 1;
  }

  if (daemonize) {
    pid_t process_id = 0;
    pid_t sid = 0;
    process_id = fork();
    if (process_id < 0) {
      fprintf(stderr, "fork failed!\n");
      exit(1);
    }

    if (process_id > 0) {
      fprintf(stderr, "pid of child process %d \n", process_id);
      exit(0);
    }
    umask(0);
    sid = setsid();
    if (sid < 0) {
      exit(1);
    }

    chdir("/");
    if (!debug) {
      close(STDIN_FILENO);
      close(STDOUT_FILENO);
      close(STDERR_FILENO);
    }
  }

  for (i = i + 1; i < argc; i++) {
    if (strcmp(argv[i], "WID") == 0)
      addArguments(widArgv, 1);
    else
      addArguments(&argv[i], 1);
  }

  if (!nChildArgv) {
    fprintf(stderr, "%s: Error: couldn't create command line\n", argv[0]);
    usage();

    return 1;
  }

  addArguments(&endArg, 1);

  init_x11();
  if (!display)
    return 1;

  if (fullscreen || overrideroot) {
    window.x = 0;
    window.y = 0;
    window.width = DisplayWidth(display, screen);
    window.height = DisplayHeight(display, screen);
  }
  int depth = 0, flags = CWOverrideRedirect | CWBackingStore;
  Visual *visual = NULL;

  if (!find_desktop_window(&window.root, &window.desktop)) {
    fprintf(stderr, NAME ": Error: couldn't find desktop window\n");
    return 1;
  }

  if (argb && get_argb_visual(&visual, &depth)) {
    have_argb_visual = true;
    window.visual = visual;
    window.colourmap = XCreateColormap(display, DefaultRootWindow(display),
                                       window.visual, AllocNone);
  } else {
    window.visual = DefaultVisual(display, screen);
    window.colourmap = DefaultColormap(display, screen);
    depth = CopyFromParent;
    visual = CopyFromParent;
  }

  Atom xa;
  if (overrideroot) {
    /* An override_redirect True window.
     * No WM hints or button processing needed. */
    XSetWindowAttributes attrs = {ParentRelative,
                                  0L,
                                  0,
                                  0L,
                                  0,
                                  0,
                                  Always,
                                  0L,
                                  0L,
                                  False,
                                  StructureNotifyMask | ExposureMask,
                                  0L,
                                  True,
                                  0,
                                  0};

    if (have_argb_visual) {
      attrs.colormap = window.colourmap;
      flags |= CWBorderPixel | CWColormap;
    } else {
      /* ParentRelative: the picture of the root window stays visible until the
       * program inside draws, instead of black. */
      flags |= CWBackPixmap;
    }

    window.window = XCreateWindow(display, window.root, window.x, window.y,
                                  window.width, window.height, 0, depth,
                                  InputOutput, visual, flags, &attrs);
    XLowerWindow(display, window.window);
    xa = ATOM(_NET_WM_WINDOW_TYPE);

    Atom prop;
    if (set_desktop_type) {
      prop = ATOM(_NET_WM_WINDOW_TYPE_DESKTOP);
    } else {
      prop = ATOM(_NET_WM_WINDOW_TYPE_NORMAL);
    }

    XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&prop, 1);
    fprintf(stderr, NAME ": window type - override\n");
    fflush(stderr);
  } else if (override) {
    /* An override_redirect True window.
     * No WM hints or button processing needed. */
    XSetWindowAttributes attrs = {ParentRelative,
                                  0L,
                                  0,
                                  0L,
                                  0,
                                  0,
                                  Always,
                                  0L,
                                  0L,
                                  False,
                                  StructureNotifyMask | ExposureMask,
                                  0L,
                                  True,
                                  0,
                                  0};

    if (have_argb_visual) {
      attrs.colormap = window.colourmap;
      flags |= CWBorderPixel | CWColormap;
    } else {
      flags |= CWBackPixel;
    }

    window.window = XCreateWindow(display, window.desktop, window.x, window.y,
                                  window.width, window.height, 0, depth,
                                  InputOutput, visual, flags, &attrs);
    XLowerWindow(display, window.window);

    fprintf(stderr, NAME ": window type - override\n");
    fflush(stderr);
  } else {
    XSetWindowAttributes attrs = {ParentRelative,
                                  0L,
                                  0,
                                  0L,
                                  0,
                                  0,
                                  Always,
                                  0L,
                                  0L,
                                  False,
                                  StructureNotifyMask | ExposureMask |
                                      ButtonPressMask | ButtonReleaseMask,
                                  0L,
                                  False,
                                  0,
                                  0};

    XWMHints wmHint;

    if (have_argb_visual) {
      attrs.colormap = window.colourmap;
      flags |= CWBorderPixel | CWColormap;
    } else {
      flags |= CWBackPixel;
    }

    window.window = XCreateWindow(display, window.root, window.x, window.y,
                                  window.width, window.height, 0, depth,
                                  InputOutput, visual, flags, &attrs);

    wmHint.flags = InputHint | StateHint;
    // wmHint.input = undecorated ? False : True;
    wmHint.input = !noFocus;
    wmHint.initial_state = NormalState;

    XSetWMProperties(display, window.window, NULL, NULL, argv, argc, NULL,
                     &wmHint, NULL);

    xa = ATOM(_NET_WM_WINDOW_TYPE);
    Atom prop;
    if (set_desktop_type) {
      prop = ATOM(_NET_WM_WINDOW_TYPE_DESKTOP);
    } else {
      prop = ATOM(_NET_WM_WINDOW_TYPE_NORMAL);
    }

    XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&prop, 1);

    if (undecorated) {
      xa = ATOM(_MOTIF_WM_HINTS);
      if (xa != None) {
        long prop[5] = {2, 0, 0, 0, 0};
        XChangeProperty(display, window.window, xa, xa, 32, PropModeReplace,
                        (unsigned char *)prop, 5);
      }
    }

    /* Below other windows */
    if (below) {

      xa = ATOM(_WIN_LAYER);
      if (xa != None) {
        long prop = 0;

        XChangeProperty(display, window.window, xa, XA_CARDINAL, 32,
                        PropModeAppend, (unsigned char *)&prop, 1);
      }

      xa = ATOM(_NET_WM_STATE);
      if (xa != None) {
        Atom xa_prop = ATOM(_NET_WM_STATE_BELOW);

        XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeAppend,
                        (unsigned char *)&xa_prop, 1);
      }
    }

    /* Above other windows */
    if (above) {

      xa = ATOM(_WIN_LAYER);
      if (xa != None) {
        long prop = 6;

        XChangeProperty(display, window.window, xa, XA_CARDINAL, 32,
                        PropModeAppend, (unsigned char *)&prop, 1);
      }

      xa = ATOM(_NET_WM_STATE);
      if (xa != None) {
        Atom xa_prop = ATOM(_NET_WM_STATE_ABOVE);

        XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeAppend,
                        (unsigned char *)&xa_prop, 1);
      }
    }

    /* Sticky */
    if (sticky) {

      xa = ATOM(_NET_WM_DESKTOP);
      if (xa != None) {
        CARD32 xa_prop = 0xFFFFFFFF;

        XChangeProperty(display, window.window, xa, XA_CARDINAL, 32,
                        PropModeAppend, (unsigned char *)&xa_prop, 1);
      }

      xa = ATOM(_NET_WM_STATE);
      if (xa != None) {
        Atom xa_prop = ATOM(_NET_WM_STATE_STICKY);

        XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeAppend,
                        (unsigned char *)&xa_prop, 1);
      }
    }

    /* Skip taskbar */
    if (skip_taskbar) {

      xa = ATOM(_NET_WM_STATE);
      if (xa != None) {
        Atom xa_prop = ATOM(_NET_WM_STATE_SKIP_TASKBAR);

        XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeAppend,
                        (unsigned char *)&xa_prop, 1);
      }
    }

    /* Skip pager */
    if (skip_pager) {

      xa = ATOM(_NET_WM_STATE);
      if (xa != None) {
        Atom xa_prop = ATOM(_NET_WM_STATE_SKIP_PAGER);

        XChangeProperty(display, window.window, xa, XA_ATOM, 32, PropModeAppend,
                        (unsigned char *)&xa_prop, 1);
      }
    }
  }

  if (opacity != OPAQUE)
    setWindowOpacity(opacity);

  if (noInput) {
    Region region;

    region = XCreateRegion();
    if (region) {
      XShapeCombineRegion(display, window.window, ShapeInput, 0, 0, region,
                          ShapeSet);
      XDestroyRegion(region);
    }
  }

  if (shape) {
    mask =
        XCreatePixmap(display, window.window, window.width, window.height, 1);
    mask_gc = XCreateGC(display, mask, 0, &xgcv);

    switch (shape) {
    // Nothing special to be done if it's a rectangle
    case SHAPE_CIRCLE:
      /* fill mask */
      XSetForeground(display, mask_gc, 0);
      XFillRectangle(display, mask, mask_gc, 0, 0, window.width, window.height);

      XSetForeground(display, mask_gc, 1);
      XFillArc(display, mask, mask_gc, 0, 0, window.width, window.height, 0,
               23040);
      break;

    case SHAPE_TRIG: {
      XPoint points[3] = {{0, window.height},
                          {window.width / 2, 0},
                          {window.width, window.height}};

      XSetForeground(display, mask_gc, 0);
      XFillRectangle(display, mask, mask_gc, 0, 0, window.width, window.height);

      XSetForeground(display, mask_gc, 1);
      XFillPolygon(display, mask, mask_gc, points, 3, Complex, CoordModeOrigin);
    }

    break;

    default:
      break;
    }
    /* combine */
    XShapeCombineMask(display, window.window, ShapeBounding, 0, 0, mask,
                      ShapeSet);
  }

  sigset_t handled, before;
  int signals = -1;

  if (pauseSocket) {
    /* With backing store the X server keeps drawing a covered window, and never
     * reports that it is covered. */
    XSetWindowAttributes plain = {.backing_store = NotUseful};
    XChangeWindowAttributes(display, window.window, CWBackingStore, &plain);
    XSelectInput(display, window.window,
                 VisibilityChangeMask | SubstructureNotifyMask);
    if (pauseWindows) {
      internAtoms();
      XSetErrorHandler(ignoreError);
      XSelectInput(display, DefaultRootWindow(display),
                   SubstructureNotifyMask | PropertyChangeMask);
    }
    sigemptyset(&handled);
    sigaddset(&handled, SIGCHLD);
    sigaddset(&handled, SIGTERM);
    sigaddset(&handled, SIGINT);
    sigprocmask(SIG_BLOCK, &handled, &before);
    signals = signalfd(-1, &handled, SFD_CLOEXEC);
    if (signals < 0) {
      perror(NAME ": signalfd");
      return 1;
    }
  }

  XMapWindow(display, window.window);

  XSync(display, False);

  sprintf(widArg, "0x%x", (int)window.window);

  pid = fork();

  switch (pid) {
  case -1:
    perror("fork");
    return 1;
  case 0:
    if (pauseSocket)
      sigprocmask(SIG_SETMASK, &before, NULL);
    execvp(childArgv[0], childArgv);
    perror(childArgv[0]);
    exit(2);
    break;
  default:
    break;
  }

  if (pauseSocket) {
    status = waitAndPause(signals, window.window);
  } else {
    signal(SIGTERM, sigHandler);
    signal(SIGINT, sigHandler);
    while (waitpid(pid, &status, 0) == -1 && errno == EINTR)
      ;
  }
  if (WIFEXITED(status) && (WEXITSTATUS(status) != 0 || debug))
    fprintf(stderr, "%s died, exit status %d\n", childArgv[0],
            WEXITSTATUS(status));

  XDestroyWindow(display, window.window);
  XCloseDisplay(display);

  return 0;
}
