#include "local_mouse_sdl.h"

extern "C" int mohu_mkb_pump_local_mouse(void) {
    if (!psx_local_mouse_installed()) return 0;
    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) return 0;

    SDL_PumpEvents();
    SDL_Event event;
    int count = 0;
    while (count < 256 &&
           SDL_PeepEvents(&event, 1, SDL_PEEKEVENT,
                          SDL_FIRSTEVENT, SDL_LASTEVENT) > 0 &&
           event.type == SDL_MOUSEMOTION) {
        if (SDL_PeepEvents(&event, 1, SDL_GETEVENT,
                           SDL_FIRSTEVENT, SDL_LASTEVENT) <= 0) break;
        (void)psx_local_mouse_event(event);
        ++count;
    }
    return count;
}
