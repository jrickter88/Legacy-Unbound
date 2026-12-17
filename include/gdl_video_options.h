/* The [video] settings as a list the game's own Options > Graphics page
 * shows and changes (src/game/gfx_menu.c, src/platform/sdl/video_options.c).
 * Settings that don't apply on this platform are left out of the list
 * (fullscreen and vsync on the Switch). Each change applies at once where
 * the renderer can take it; the others are marked restart-only and apply
 * at the next start. Each change is written to gdl.ini as it is made. */
#ifndef GDL_VIDEO_OPTIONS_H
#define GDL_VIDEO_OPTIONS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The options this platform shows. */
int gdl_video_option_count(void);
/* Option i's name and its current choice, as the page shows them. The
 * game's font has letters, digits, '/', '.', ',' and brackets, but no ':',
 * '-' or '+', so the words keep to those. */
const char *gdl_video_option_label(int i);
const char *gdl_video_option_value(int i);
/* Calls fn with every word option i can show, on any platform: each
 * choice's at the renderer's view now (gdl_video_view_w and _scale), and
 * HD Textures' with no pack (the menu fit check, src/game/menu_fit.c). */
void gdl_video_option_each_word(int i, void (*fn)(const char *word, void *ctx), void *ctx);
/* 1 if option i only takes effect when the game starts again. */
int gdl_video_option_restart(int i);
/* 1 if option i's choice differs from what the running game uses (a
 * restart-only option changed this run). */
int gdl_video_option_pending(int i);
/* The next (dir > 0) or previous choice for option i, wrapping, applied
 * at once where it can be. Resolution and Anti Aliasing skip choices above
 * this device's caps (gdl_config_apply_caps). */
void gdl_video_option_step(int i, int dir);
/* Opening the page reads each option's current choice from the running
 * game. Each step saves that option to gdl.ini at once (gdl_setting_save),
 * so a game closed on the page (Android's Recents) keeps it; closing the
 * page saves any a step couldn't. close returns how many it saved, or -1
 * if there is no settings file to save them in. */
void gdl_video_options_open(void);
int gdl_video_options_close(void);
/* The renderer's back buffer, for the Resolution line's pixels: its width
 * at 1x (640, wider with widescreen on) and its scale; 0 before there is
 * one (src/platform/gl/gl_d3d.c sets them each frame). */
extern int gdl_video_view_w, gdl_video_view_scale;
/* 1 if there is an HD texture pack to turn on (gl_d3d.c sets it); NULL
 * is taken as yes. Without one HD Textures shows "No pack" and doesn't
 * step. */
extern int (*gdl_video_hd_pack)(void);

#ifdef __cplusplus
}
#endif

#endif /* GDL_VIDEO_OPTIONS_H */
