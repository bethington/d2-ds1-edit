/* input.c -- see input.h for why this exists and how to use it. */

#include <stdio.h>
#include <string.h>
#include <allegro5/allegro.h>
#include "structs.h"
#include "ui/compat.h"
#include "ui/input.h"
#include "misc.h"   /* ds1edit_recreate_render_targets */

unsigned char a5_key_hit[ALLEGRO_KEY_MAX];
unsigned char a5_key_suppressed[ALLEGRO_KEY_MAX];
unsigned char a5_mb_hit[DS1_MOUSE_BUTTON_MAX];
int a5_display_closed;

unsigned long a5_input_frames;
unsigned long a5_input_events;
unsigned long a5_input_timer_events;

static int input_resize_pending;
static int input_display_lost;

int input_properties_panel_owns_undo(int visible, int editing, int pending_count)
{
   return visible && (editing || pending_count > 0);
}

int input_undo_shortcut_hit(int properties_panel_owns_undo)
{
   return (key_pressed(KEY_LCONTROL) || key_pressed(KEY_RCONTROL)) &&
          (key_hit(KEY_U) ||
           (!properties_panel_owns_undo && key_hit(ALLEGRO_KEY_Z)));
}

int input_escape_may_quit(int panel_editing, int panel_has_focus)
{
   return !panel_editing && !panel_has_focus;
}

int input_right_press_on_map(int held, int hit, int over_panel, int was_on_map)
{
   if (!held)
      return 0;
   return hit ? !over_panel : was_on_map;
}

int input_quit_needs_prompt(int any_map_dirty, int panel_pending_count)
{
   return any_map_dirty || panel_pending_count > 0;
}

int input_delete_hits_tiles(int tile_mode, int paste_preview_active)
{
   /* Ctrl+Del is Delete Map, and Ctrl+Shift+Del isn't a tile delete either. */
   if (al_key_down(&a5_kb_state, ALLEGRO_KEY_LCTRL) ||
       al_key_down(&a5_kb_state, ALLEGRO_KEY_RCTRL))
      return FALSE;
#ifdef __APPLE__
   /* Cmd works wherever Ctrl does. */
   if (al_key_down(&a5_kb_state, ALLEGRO_KEY_COMMAND))
      return FALSE;
#endif
   return tile_mode && !paste_preview_active &&
          (key_hit(KEY_DEL) || key_hit(KEY_DEL_PAD));
}

void input_init(void)
{
   memset(a5_key_hit, 0, sizeof(a5_key_hit));
   memset(a5_mb_hit, 0, sizeof(a5_mb_hit));
   a5_display_closed = 0;
   input_resize_pending = 0;
   input_display_lost = 0;
   a5_input_frames = 0;
   a5_input_events = 0;
   a5_input_timer_events = 0;

   memset(a5_key_suppressed, 0, sizeof(a5_key_suppressed));
   al_get_keyboard_state(&a5_kb_state);
   a5_get_mouse_state(&a5_ms_state);
}

void input_begin_frame(void)
{
   memset(a5_key_hit, 0, sizeof(a5_key_hit));
   memset(a5_mb_hit, 0, sizeof(a5_mb_hit));
}

void input_suppress_held(void)
{
   int k;

   /* Deliberately does not re-poll: it masks what the editor currently
      believes is held, which the surrounding pump has just refreshed.
      Re-polling here would race the caller and makes this untestable. */
   for (k = 1; k < ALLEGRO_KEY_MAX; k++)
   {
      if (al_key_down(&a5_kb_state, k))
         a5_key_suppressed[k] = 1;
   }

   memset(a5_key_hit, 0, sizeof(a5_key_hit));
   memset(a5_mb_hit, 0, sizeof(a5_mb_hit));
}

void input_forget_held(void)
{
   /* Focus loss and modal entry want the same thing: stop believing anything
      is held, because the release will not be delivered to the code that
      cares about it. Focus loss does need a fresh sample first -- it arrives
      as an event, mid-drain, before input_end_frame() has run. */
   al_get_keyboard_state(&a5_kb_state);
   input_suppress_held();
}

void input_discard_pending(void)
{
   if (a5_event_queue != NULL)
      al_flush_event_queue(a5_event_queue);

   memset(a5_key_hit, 0, sizeof(a5_key_hit));
   memset(a5_mb_hit, 0, sizeof(a5_mb_hit));
   input_suppress_held();
}

/* A modifier held when a modal opened is suppressed until it's pressed again,
   which input_note_event() sees as its KEY_DOWN. On macOS that KEY_DOWN may
   never come: a native panel opened with Cmd+Shift+O takes the Cmd release,
   Allegro still has Cmd down, and the next press changes nothing it can see.
   The first Cmd shortcut after the panel then read as the bare key, so
   Cmd+Shift+B did nothing until it was tried again. A typed key carries the
   modifiers really held, so it ends the suppression of those that are down. */
void input_note_held_modifiers(int keymods)
{
   static const struct { int mod; int key; } map[] = {
      { ALLEGRO_KEYMOD_SHIFT,   ALLEGRO_KEY_LSHIFT },
      { ALLEGRO_KEYMOD_SHIFT,   ALLEGRO_KEY_RSHIFT },
      { ALLEGRO_KEYMOD_CTRL,    ALLEGRO_KEY_LCTRL },
      { ALLEGRO_KEYMOD_CTRL,    ALLEGRO_KEY_RCTRL },
      { ALLEGRO_KEYMOD_ALT,     ALLEGRO_KEY_ALT },
      { ALLEGRO_KEYMOD_ALTGR,   ALLEGRO_KEY_ALTGR },
      { ALLEGRO_KEYMOD_LWIN,    ALLEGRO_KEY_LWIN },
      { ALLEGRO_KEYMOD_RWIN,    ALLEGRO_KEY_RWIN },
      { ALLEGRO_KEYMOD_COMMAND, ALLEGRO_KEY_COMMAND },
   };
   size_t i;

   for (i = 0; i < sizeof(map) / sizeof(map[0]); i++)
      if ((keymods & map[i].mod) && al_key_down(&a5_kb_state, map[i].key))
         a5_key_suppressed[map[i].key] = 0;
}

void input_note_event(const ALLEGRO_EVENT *ev)
{
   if (ev == NULL)
      return;

   a5_input_events++;

   switch (ev->type)
   {
   case ALLEGRO_EVENT_KEY_DOWN:
      if (ev->keyboard.keycode > 0 && ev->keyboard.keycode < ALLEGRO_KEY_MAX)
      {
         /* A real press: whatever we were masking off after a focus loss is
            over, this key is legitimately down again. */
         a5_key_suppressed[ev->keyboard.keycode] = 0;
         a5_key_hit[ev->keyboard.keycode] = 1;
      }
      break;

   case ALLEGRO_EVENT_KEY_CHAR:
      input_note_held_modifiers(ev->keyboard.modifiers);
      break;

   case ALLEGRO_EVENT_MOUSE_BUTTON_DOWN:
      if (ev->mouse.button < DS1_MOUSE_BUTTON_MAX)
         a5_mb_hit[ev->mouse.button] = 1;
      break;

   case ALLEGRO_EVENT_TIMER:
      /* Not acted on here -- the main loop owns timer semantics -- but seeing
         one proves the real queue reaches this layer. */
      a5_input_timer_events++;
      break;

   case ALLEGRO_EVENT_DISPLAY_CLOSE:
      a5_display_closed = 1;
      break;

   case ALLEGRO_EVENT_DISPLAY_RESIZE:
      /* Acknowledge first -- until we do, Allegro holds the display at the old
         size and further resize events queue up behind this one. Then rebuild
         the offscreen targets, which are sized from glb_config.screen and are
         what everything actually draws into. */
      al_acknowledge_resize(ev->display.source);
      glb_config.screen.width = al_get_display_width(ev->display.source);
      glb_config.screen.height = al_get_display_height(ev->display.source);
      ds1edit_recreate_render_targets();
      input_resize_pending = 1;
      break;

   case ALLEGRO_EVENT_DISPLAY_LOST:
      /* Direct3D device loss: video bitmaps are gone until FOUND. Nothing to
         do but remember it; Allegro stops presenting and the loop idles. */
      input_display_lost = 1;
      break;

   case ALLEGRO_EVENT_DISPLAY_FOUND:
      /* The device is back. Anything that fell back to system memory while it
         was away is a silent slowdown, so promote it all again. */
      input_display_lost = 0;
      ds1edit_restore_gpu_bitmaps();
      break;

   case ALLEGRO_EVENT_DISPLAY_SWITCH_OUT:
      /* The key-up for anything held right now will be delivered to whichever
         window takes focus, never to us. Forget it all rather than latch. */
      input_forget_held();
      break;

   default:
      break;
   }
}

void input_end_frame(void)
{
   a5_input_frames++;
   al_get_keyboard_state(&a5_kb_state);
   a5_get_mouse_state(&a5_ms_state);
}

void input_pump(void)
{
   ALLEGRO_EVENT ev;

   input_begin_frame();

   if (a5_event_queue != NULL)
   {
      while (al_get_next_event(a5_event_queue, &ev))
         input_note_event(&ev);
   }

   input_end_frame();
}

int input_display_is_lost(void)
{
   return input_display_lost;
}

int input_take_resize(void)
{
   int r = input_resize_pending;
   input_resize_pending = 0;
   return r;
}
