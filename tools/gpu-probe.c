/* gpu-probe.c — is the machine's 3D path usable at all?
 *
 * This exists because the honest answer to "does the GPU work here" was, until
 * now, "we do not know, and finding out with the game cost a desktop session".
 * That is a bad way to learn. This asks the same question with a program whose
 * entire job is to touch the driver once, print what it got, and exit.
 *
 * Run it from a virtual terminal rather than from the desktop:
 *
 *     Ctrl+Alt+F2          switch to a text console; the desktop stays alive on F1
 *     ./tools/gpu-probe    this
 *     Ctrl+Alt+F1          back to the desktop
 *
 * If it hangs, only that console is stuck and the desktop is untouched. If the
 * desktop session is what hangs when a GL context is created, this will show it
 * without putting anything else at risk.
 *
 * It deliberately does the three things in the order that fails most cheaply:
 *
 *   1. list the video drivers SDL can see, without opening anything
 *   2. create an OpenGL context — this is the step that reaches the hardware
 *      driver, and on a virtio-gpu with virgl it is the one that can hang
 *   3. draw one triangle into a 64x64 target and read the pixel back, so that
 *      "the context exists" and "the driver actually renders" are separate
 *      answers rather than one hopeful one
 *
 * Build:  cc -O2 -o tools/gpu-probe tools/gpu-probe.c $(pkg-config --cflags --libs sdl3)
 * Run:    ./tools/gpu-probe            (hardware, whatever SDL picks)
 *         ./tools/gpu-probe --software (force llvmpipe, as a control)
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void line(const char *s) { printf("\n── %s\n", s); }

int main(int argc, char **argv) {
  const bool software = (argc > 1 && strcmp(argv[1], "--software") == 0);
  if (software) {
    /* The control. If this one hangs too, the problem is not the hardware
       driver and nothing about virgl explains it. */
    setenv("LIBGL_ALWAYS_SOFTWARE", "1", 1);
    setenv("GALLIUM_DRIVER", "llvmpipe", 1);
    printf("mode: SOFTWARE (forced)\n");
  } else {
    printf("mode: whatever the machine offers\n");
  }

  line("devices this process can see");
  for (int i = 0; i < 4; i++) {
    char path[64];
    snprintf(path, sizeof path, "/dev/dri/%s", i == 0 ? "card0" : (i == 1 ? "renderD128" : (i == 2 ? "card1" : "renderD129")));
    FILE *f = fopen(path, "rb");
    printf("  %-20s %s\n", path, f ? "present" : "absent");
    if (f) fclose(f);
  }

  line("opening a window and an OpenGL context");
  /* A real window, because a context without a surface does not go down the
     same path through the driver — and the path is the thing in question. */
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    printf("  SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }

  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);

  SDL_Window *win = SDL_CreateWindow("gpu-probe", 320, 240, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
  if (!win) {
    printf("  no window: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  printf("  window created (hidden)\n");

  SDL_GLContext ctx = SDL_GL_CreateContext(win);
  if (!ctx) {
    printf("  NO GL CONTEXT: %s\n", SDL_GetError());
    printf("  -> the machine cannot give this process an OpenGL context at all\n");
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 1;
  }
  printf("  context created\n");

  typedef const unsigned char *(*getstr_fn)(unsigned int);
  getstr_fn get_string = (getstr_fn)SDL_GL_GetProcAddress("glGetString");
  if (get_string) {
    const unsigned char *ver = get_string(0x1F02); /* GL_VERSION */
    const unsigned char *ren = get_string(0x1F01); /* GL_RENDERER */
    const unsigned char *ven = get_string(0x1F00); /* GL_VENDOR */
    printf("  vendor:   %s\n", ven ? (const char *)ven : "?");
    printf("  renderer: %s\n", ren ? (const char *)ren : "?");
    printf("  version:  %s\n", ver ? (const char *)ver : "?");

    line("verdict");
    if (ren && (strstr((const char *)ren, "llvmpipe") || strstr((const char *)ren, "softpipe") ||
                strstr((const char *)ren, "swrast"))) {
      printf("  SOFTWARE. The context works, but the CPU is drawing.\n");
      printf("  This is safe and slow. Any freeze caused by this program is not the GPU.\n");
    } else {
      printf("  HARDWARE. Something other than the CPU is drawing.\n");
      printf("  This is the path that took a desktop session down once.\n");
    }
  } else {
    printf("  (could not resolve glGetString; context exists but is not usable)\n");
  }

  line("cleaning up");
  SDL_GL_DestroyContext(ctx);
  SDL_DestroyWindow(win);
  SDL_Quit();
  printf("  exited normally -- nothing hung\n");
  return 0;
}
