/* Input edge-detection and modal isolation.
 *
 * These two rules are what the Allegro 4 spin-waits used to enforce by
 * blocking, and both were broken in the port at some point:
 *
 *   key_hit() must be true only on the frame a key goes down, so a command
 *   fires once per press instead of sixty times a second while held.
 *
 *   input_suppress_held() must make a held key read as not-held until it is
 *   pressed again, so the keypress that opens a dialog cannot immediately
 *   trigger that dialog's own shortcut. Escape opened the quit menu and
 *   dismissed it on the same frame for want of this.
 *
 * ALLEGRO_KEYBOARD_STATE is a plain bitfield, so a state can be built by hand
 * here and no display, keyboard driver or window is needed.
 */

#include <string.h>
#include "unity/unity.h"

#include <allegro5/allegro.h>
#include "structs.h"
#include "ui/input.h"

/* The globals the input layer and compat.h operate on. Provided here rather
   than linking globals.c, which drags in the whole editor. */
ALLEGRO_KEYBOARD_STATE a5_kb_state;
ALLEGRO_MOUSE_STATE    a5_ms_state;
ALLEGRO_DISPLAY       *a5_display     = NULL;
ALLEGRO_EVENT_QUEUE   *a5_event_queue = NULL;

/* Pulled in by input.c's resize branch, which these tests never reach. */
CONFIG_S glb_config;
void ds1edit_recreate_render_targets(void) { }

/* Device-loss recovery lives in main.c; the input layer only has to call it at
   the right moment, which is what the DISPLAY_LOST/FOUND tests check. */
static int restore_calls;
void ds1edit_restore_gpu_bitmaps(void) { restore_calls++; }

/* Mirrors compat.h's key_pressed() without pulling in the editor's headers. */
static bool key_is_down(int k)
{
   return al_key_down(&a5_kb_state, k) && !a5_key_suppressed[k];
}

static void hold_key(int keycode)
{
   a5_kb_state.__key_down__internal__[keycode / 32] |= 1u << (keycode % 32);
}

static void release_key(int keycode)
{
   a5_kb_state.__key_down__internal__[keycode / 32] &= ~(1u << (keycode % 32));
}

static ALLEGRO_EVENT key_down_event(int keycode)
{
   ALLEGRO_EVENT ev;
   memset(&ev, 0, sizeof(ev));
   ev.keyboard.type = ALLEGRO_EVENT_KEY_DOWN;
   ev.keyboard.keycode = keycode;
   return ev;
}

void setUp(void)
{
   restore_calls = 0;
   memset(&a5_kb_state, 0, sizeof(a5_kb_state));
   memset(a5_key_hit, 0, sizeof(a5_key_hit));
   memset(a5_key_suppressed, 0, sizeof(a5_key_suppressed));
   memset(a5_mb_hit, 0, sizeof(a5_mb_hit));
}

void tearDown(void)
{
}

void test_editor_undo_shortcuts_fire_once_and_respect_active_property_edits(void)
{
   ALLEGRO_EVENT z = key_down_event(ALLEGRO_KEY_Z);
   ALLEGRO_EVENT u = key_down_event(ALLEGRO_KEY_U);
   hold_key(ALLEGRO_KEY_LCTRL);

   input_begin_frame();
   input_note_event(&z);
   TEST_ASSERT_TRUE(input_undo_shortcut_hit(0));
   /* A visible but idle panel must not steal undo from the map. */
   TEST_ASSERT_FALSE(input_properties_panel_owns_undo(1, 0, 0));
   TEST_ASSERT_TRUE(input_undo_shortcut_hit(
       input_properties_panel_owns_undo(1, 0, 0)));
   TEST_ASSERT_TRUE(input_properties_panel_owns_undo(1, 1, 0));
   TEST_ASSERT_TRUE(input_properties_panel_owns_undo(1, 0, 1));
   TEST_ASSERT_FALSE(input_undo_shortcut_hit(
       input_properties_panel_owns_undo(1, 1, 0)));
   TEST_ASSERT_FALSE(input_undo_shortcut_hit(
       input_properties_panel_owns_undo(1, 0, 1)));
   input_begin_frame();
   TEST_ASSERT_FALSE(input_undo_shortcut_hit(0));

   input_begin_frame();
   input_note_event(&u);
   TEST_ASSERT_TRUE(input_undo_shortcut_hit(1));
   release_key(ALLEGRO_KEY_LCTRL);
   TEST_ASSERT_FALSE(input_undo_shortcut_hit(0));
}

void test_escape_only_asks_to_quit_when_the_panel_does_not_own_it(void)
{
   TEST_ASSERT_TRUE(input_escape_may_quit(0, 0));
   TEST_ASSERT_FALSE(input_escape_may_quit(1, 0));
   TEST_ASSERT_FALSE(input_escape_may_quit(0, 1));
   TEST_ASSERT_FALSE(input_escape_may_quit(1, 1));
}

void test_a_right_press_belongs_to_where_it_began(void)
{
   /* args: held, hit, over_panel, was_on_map */
   TEST_ASSERT_TRUE(input_right_press_on_map(1, 1, 0, 0));
   TEST_ASSERT_FALSE(input_right_press_on_map(1, 1, 1, 0));
   TEST_ASSERT_FALSE(input_right_press_on_map(1, 1, 1, 1));

   /* Held and dragged across the panel's edge, either way. */
   TEST_ASSERT_FALSE(input_right_press_on_map(1, 0, 0, 0));
   TEST_ASSERT_TRUE(input_right_press_on_map(1, 0, 1, 1));

   /* Up again: the next press starts afresh. */
   TEST_ASSERT_FALSE(input_right_press_on_map(0, 0, 0, 1));
}

void test_quit_asks_for_unsaved_maps_or_pending_panel_values(void)
{
   TEST_ASSERT_FALSE(input_quit_needs_prompt(0, 0));
   TEST_ASSERT_TRUE(input_quit_needs_prompt(1, 0));
   TEST_ASSERT_TRUE(input_quit_needs_prompt(0, 2));
   TEST_ASSERT_TRUE(input_quit_needs_prompt(1, 2));
}

/* ---- Delete: the selected tiles, and nothing else ---------------------- */

void test_delete_key_hits_tiles_once_per_press_on_either_key(void)
{
   ALLEGRO_EVENT del = key_down_event(ALLEGRO_KEY_DELETE);
   ALLEGRO_EVENT pad = key_down_event(ALLEGRO_KEY_PAD_DELETE);

   input_begin_frame();
   TEST_ASSERT_FALSE(input_delete_hits_tiles(1, 0));

   input_begin_frame();
   input_note_event(&del);
   hold_key(ALLEGRO_KEY_DELETE);
   TEST_ASSERT_TRUE(input_delete_hits_tiles(1, 0));

   /* Still held: each frame's delete would push another undo buffer, and the
      first Ctrl+Z would then undo a delete that removed nothing. */
   input_begin_frame();
   TEST_ASSERT_FALSE(input_delete_hits_tiles(1, 0));

   release_key(ALLEGRO_KEY_DELETE);
   input_begin_frame();
   input_note_event(&pad);
   TEST_ASSERT_TRUE(input_delete_hits_tiles(1, 0));
}

void test_delete_key_leaves_tiles_alone_outside_tile_mode_and_during_paste(void)
{
   ALLEGRO_EVENT del = key_down_event(ALLEGRO_KEY_DELETE);

   input_begin_frame();
   input_note_event(&del);

   TEST_ASSERT_FALSE(input_delete_hits_tiles(0, 0));
   TEST_ASSERT_FALSE(input_delete_hits_tiles(1, 1));
}

/* Ctrl+Del is Delete Map; Ctrl+KeypadDel and Ctrl+Shift+Del must not take
   tiles either. */
void test_delete_key_ignored_while_ctrl_held(void)
{
   ALLEGRO_EVENT del = key_down_event(ALLEGRO_KEY_DELETE);
   ALLEGRO_EVENT pad = key_down_event(ALLEGRO_KEY_PAD_DELETE);

   hold_key(ALLEGRO_KEY_RCTRL);
   input_begin_frame();
   input_note_event(&pad);
   TEST_ASSERT_FALSE(input_delete_hits_tiles(1, 0));

   hold_key(ALLEGRO_KEY_LSHIFT);
   input_begin_frame();
   input_note_event(&del);
   TEST_ASSERT_FALSE(input_delete_hits_tiles(1, 0));
   release_key(ALLEGRO_KEY_LSHIFT);
   release_key(ALLEGRO_KEY_RCTRL);

   input_begin_frame();
   input_note_event(&del);
   TEST_ASSERT_TRUE(input_delete_hits_tiles(1, 0));
}

/* ---- key_hit: once per press, not once per frame ---------------------- */

void test_key_hit_fires_on_the_frame_the_key_goes_down(void)
{
   ALLEGRO_EVENT ev = key_down_event(ALLEGRO_KEY_U);

   input_begin_frame();
   input_note_event(&ev);

   TEST_ASSERT_TRUE(key_hit(ALLEGRO_KEY_U));
}

void test_key_hit_is_clear_on_later_frames_while_still_held(void)
{
   ALLEGRO_EVENT ev = key_down_event(ALLEGRO_KEY_U);

   input_begin_frame();
   input_note_event(&ev);
   hold_key(ALLEGRO_KEY_U);          /* finger still down */
   TEST_ASSERT_TRUE(key_hit(ALLEGRO_KEY_U));

   /* Next frame: no new KEY_DOWN, because auto-repeat arrives as KEY_CHAR. */
   input_begin_frame();
   TEST_ASSERT_FALSE(key_hit(ALLEGRO_KEY_U));

   /* ...but it is still held, which is a different question. */
   TEST_ASSERT_TRUE(key_is_down(ALLEGRO_KEY_U));
}

void test_key_hit_fires_again_after_release_and_repress(void)
{
   ALLEGRO_EVENT ev = key_down_event(ALLEGRO_KEY_U);

   input_begin_frame();
   input_note_event(&ev);
   TEST_ASSERT_TRUE(key_hit(ALLEGRO_KEY_U));

   input_begin_frame();
   TEST_ASSERT_FALSE(key_hit(ALLEGRO_KEY_U));

   input_begin_frame();
   input_note_event(&ev);
   TEST_ASSERT_TRUE(key_hit(ALLEGRO_KEY_U));
}

void test_mouse_hit_follows_the_same_rule(void)
{
   ALLEGRO_EVENT ev;
   memset(&ev, 0, sizeof(ev));
   ev.mouse.type = ALLEGRO_EVENT_MOUSE_BUTTON_DOWN;
   ev.mouse.button = 1;

   input_begin_frame();
   input_note_event(&ev);
   TEST_ASSERT_TRUE(mouse_hit(1));
   TEST_ASSERT_FALSE(mouse_hit(2));

   input_begin_frame();
   TEST_ASSERT_FALSE(mouse_hit(1));
}

/* ---- modal isolation: the Escape bug ---------------------------------- */

/* No mouse driver is installed in this binary, which is the state the editor
   runs in on a machine with no pointing device. Allegro's own calls would
   dereference the missing driver here. */
void test_no_mouse_driver_reads_as_an_idle_pointer(void)
{
   TEST_ASSERT_FALSE(al_is_mouse_installed());

   a5_ms_state.x = 123;
   a5_ms_state.buttons = 1;
   a5_get_mouse_state(&a5_ms_state);

   TEST_ASSERT_EQUAL_INT(0, a5_mouse_x);
   TEST_ASSERT_EQUAL_INT(0, a5_mouse_b);
}

void test_no_mouse_driver_ignores_warp_and_event_registration(void)
{
   TEST_ASSERT_FALSE(a5_set_mouse_xy(NULL, 10, 10));
   a5_register_mouse_events(NULL); /* a NULL queue would trap if it were used */
}

void test_suppress_held_hides_a_key_that_is_still_down(void)
{
   hold_key(ALLEGRO_KEY_ESCAPE);
   TEST_ASSERT_TRUE(key_is_down(ALLEGRO_KEY_ESCAPE));

   input_suppress_held();

   /* Physically still down, but the dialog we just opened must not see it. */
   TEST_ASSERT_TRUE(al_key_down(&a5_kb_state, ALLEGRO_KEY_ESCAPE));
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_ESCAPE));
}

void test_suppressed_key_stays_hidden_until_genuinely_repressed(void)
{
   ALLEGRO_EVENT ev = key_down_event(ALLEGRO_KEY_ESCAPE);

   hold_key(ALLEGRO_KEY_ESCAPE);
   input_suppress_held();
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_ESCAPE));

   /* Holding it for many frames changes nothing. */
   input_begin_frame();
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_ESCAPE));
   input_begin_frame();
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_ESCAPE));

   /* Release, then press again: a real new press, and it counts. */
   release_key(ALLEGRO_KEY_ESCAPE);
   input_begin_frame();
   input_note_event(&ev);
   hold_key(ALLEGRO_KEY_ESCAPE);

   TEST_ASSERT_TRUE(key_hit(ALLEGRO_KEY_ESCAPE));
   TEST_ASSERT_TRUE(key_is_down(ALLEGRO_KEY_ESCAPE));
}

void test_suppress_held_leaves_keys_that_were_up_alone(void)
{
   hold_key(ALLEGRO_KEY_ESCAPE);
   input_suppress_held();

   /* Enter was never down, so nothing about it should be masked. */
   hold_key(ALLEGRO_KEY_ENTER);
   TEST_ASSERT_TRUE(key_is_down(ALLEGRO_KEY_ENTER));
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_ESCAPE));
}

void test_suppress_held_clears_pending_edges(void)
{
   ALLEGRO_EVENT ev = key_down_event(ALLEGRO_KEY_ESCAPE);

   input_begin_frame();
   input_note_event(&ev);
   TEST_ASSERT_TRUE(key_hit(ALLEGRO_KEY_ESCAPE));

   /* Entering a modal must not hand it the edge that opened it. */
   input_suppress_held();
   TEST_ASSERT_FALSE(key_hit(ALLEGRO_KEY_ESCAPE));
}

static ALLEGRO_EVENT key_char_event(int keycode, int modifiers)
{
   ALLEGRO_EVENT ev;
   memset(&ev, 0, sizeof(ev));
   ev.keyboard.type = ALLEGRO_EVENT_KEY_CHAR;
   ev.keyboard.keycode = keycode;
   ev.keyboard.modifiers = modifiers;
   return ev;
}

/* macOS: a native panel opened with Cmd+Shift+O took the Cmd release, so
   Allegro still had Cmd down and the next Cmd press made no KEY_DOWN. Only the
   typed key said Cmd was held; until then Cmd+Shift+B read as Shift+B. */
void test_a_modifier_held_through_a_modal_counts_again_when_a_key_is_typed_with_it(void)
{
   ALLEGRO_EVENT ev = key_char_event(ALLEGRO_KEY_B,
                                     ALLEGRO_KEYMOD_COMMAND | ALLEGRO_KEYMOD_SHIFT);

   hold_key(ALLEGRO_KEY_COMMAND);
   input_suppress_held();
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_COMMAND));

   hold_key(ALLEGRO_KEY_LSHIFT);
   input_note_event(&ev);

   TEST_ASSERT_TRUE(key_is_down(ALLEGRO_KEY_COMMAND));
   TEST_ASSERT_TRUE(key_is_down(ALLEGRO_KEY_LSHIFT));
}

void test_a_key_typed_without_the_modifier_leaves_it_suppressed(void)
{
   ALLEGRO_EVENT ev = key_char_event(ALLEGRO_KEY_B, ALLEGRO_KEYMOD_SHIFT);

   hold_key(ALLEGRO_KEY_COMMAND);
   input_suppress_held();
   input_note_event(&ev);

   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_COMMAND));
}

void test_a_typed_modifier_that_reads_as_up_is_left_alone(void)
{
   ALLEGRO_EVENT ev = key_char_event(ALLEGRO_KEY_B, ALLEGRO_KEYMOD_CTRL);

   /* Escape was held into the modal; Ctrl never was. */
   hold_key(ALLEGRO_KEY_ESCAPE);
   input_suppress_held();
   input_note_event(&ev);

   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_LCTRL));
   TEST_ASSERT_FALSE(key_is_down(ALLEGRO_KEY_ESCAPE));
}

/* ---- device loss ------------------------------------------------------- */

static ALLEGRO_EVENT display_event(int type)
{
   ALLEGRO_EVENT ev;
   memset(&ev, 0, sizeof(ev));
   ev.display.type = type;
   return ev;
}

void test_display_lost_marks_the_device_lost_and_restores_nothing_yet(void)
{
   ALLEGRO_EVENT lost = display_event(ALLEGRO_EVENT_DISPLAY_LOST);

   input_note_event(&lost);

   TEST_ASSERT_TRUE(input_display_is_lost());
   TEST_ASSERT_EQUAL_INT(0, restore_calls);
}

void test_display_found_restores_video_bitmaps_once_and_clears_lost(void)
{
   ALLEGRO_EVENT lost = display_event(ALLEGRO_EVENT_DISPLAY_LOST);
   ALLEGRO_EVENT found = display_event(ALLEGRO_EVENT_DISPLAY_FOUND);

   input_note_event(&lost);
   input_note_event(&found);

   TEST_ASSERT_FALSE(input_display_is_lost());
   TEST_ASSERT_EQUAL_INT(1, restore_calls);
}

void test_display_found_without_a_loss_still_restores(void)
{
   ALLEGRO_EVENT found = display_event(ALLEGRO_EVENT_DISPLAY_FOUND);

   input_note_event(&found);

   TEST_ASSERT_EQUAL_INT(1, restore_calls);
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_display_lost_marks_the_device_lost_and_restores_nothing_yet);
   RUN_TEST(test_display_found_restores_video_bitmaps_once_and_clears_lost);
   RUN_TEST(test_display_found_without_a_loss_still_restores);
   RUN_TEST(test_editor_undo_shortcuts_fire_once_and_respect_active_property_edits);
   RUN_TEST(test_escape_only_asks_to_quit_when_the_panel_does_not_own_it);
   RUN_TEST(test_a_right_press_belongs_to_where_it_began);
   RUN_TEST(test_quit_asks_for_unsaved_maps_or_pending_panel_values);
   RUN_TEST(test_delete_key_hits_tiles_once_per_press_on_either_key);
   RUN_TEST(test_delete_key_leaves_tiles_alone_outside_tile_mode_and_during_paste);
   RUN_TEST(test_delete_key_ignored_while_ctrl_held);
   RUN_TEST(test_key_hit_fires_on_the_frame_the_key_goes_down);
   RUN_TEST(test_key_hit_is_clear_on_later_frames_while_still_held);
   RUN_TEST(test_key_hit_fires_again_after_release_and_repress);
   RUN_TEST(test_mouse_hit_follows_the_same_rule);
   RUN_TEST(test_no_mouse_driver_reads_as_an_idle_pointer);
   RUN_TEST(test_no_mouse_driver_ignores_warp_and_event_registration);
   RUN_TEST(test_suppress_held_hides_a_key_that_is_still_down);
   RUN_TEST(test_suppressed_key_stays_hidden_until_genuinely_repressed);
   RUN_TEST(test_suppress_held_leaves_keys_that_were_up_alone);
   RUN_TEST(test_suppress_held_clears_pending_edges);
   RUN_TEST(test_a_modifier_held_through_a_modal_counts_again_when_a_key_is_typed_with_it);
   RUN_TEST(test_a_key_typed_without_the_modifier_leaves_it_suppressed);
   RUN_TEST(test_a_typed_modifier_that_reads_as_up_is_left_alone);
   return UNITY_END();
}
