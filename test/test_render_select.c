/* renderer = software | gpu | auto (render_select.c). */

#include <stddef.h>

#include "unity/unity.h"
#include "render/render_select.h"

void setUp(void) {}
void tearDown(void) {}

void test_parse_accepts_the_three_values_in_any_case_with_spaces(void)
{
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_SOFTWARE, render_select_parse("software"));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_SOFTWARE, render_select_parse("  Software "));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU, render_select_parse("GPU"));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_AUTO, render_select_parse("auto"));
}

void test_parse_rejects_everything_else(void)
{
   TEST_ASSERT_EQUAL_INT(-1, render_select_parse(""));
   TEST_ASSERT_EQUAL_INT(-1, render_select_parse(NULL));
   TEST_ASSERT_EQUAL_INT(-1, render_select_parse("vulkan"));
   TEST_ASSERT_EQUAL_INT(-1, render_select_parse("soft"));
   TEST_ASSERT_EQUAL_INT(-1, render_select_parse("software2"));
}

void test_names(void)
{
   TEST_ASSERT_EQUAL_STRING("gpu", render_select_name(DS1EDIT_RENDERER_GPU));
   TEST_ASSERT_EQUAL_STRING("software", render_select_name(DS1EDIT_RENDERER_SOFTWARE));
   TEST_ASSERT_EQUAL_STRING("auto", render_select_name(DS1EDIT_RENDERER_AUTO));
   TEST_ASSERT_EQUAL_STRING("?", render_select_name(7));
}

void test_software_devices_are_recognised(void)
{
   TEST_ASSERT_TRUE(render_select_is_software_device("GDI Generic"));
   TEST_ASSERT_TRUE(render_select_is_software_device("llvmpipe (LLVM 15.0.7, 256 bits)"));
   TEST_ASSERT_TRUE(render_select_is_software_device("D3D12 (Microsoft Basic Render Driver)"));
   TEST_ASSERT_TRUE(render_select_is_software_device("Microsoft Basic Render Driver"));
   TEST_ASSERT_TRUE(render_select_is_software_device("softpipe"));
   TEST_ASSERT_FALSE(render_select_is_software_device("NVIDIA GeForce RTX 3080/PCIe/SSE2"));
   TEST_ASSERT_FALSE(render_select_is_software_device("Intel(R) UHD Graphics 630"));
   TEST_ASSERT_FALSE(render_select_is_software_device(NULL));
}

void test_resolve(void)
{
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_SOFTWARE,
                         render_select_resolve(DS1EDIT_RENDERER_SOFTWARE, "NVIDIA GeForce"));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU,
                         render_select_resolve(DS1EDIT_RENDERER_GPU, "llvmpipe"));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_SOFTWARE,
                         render_select_resolve(DS1EDIT_RENDERER_AUTO, "llvmpipe"));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU,
                         render_select_resolve(DS1EDIT_RENDERER_AUTO, "NVIDIA GeForce"));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU,
                         render_select_resolve(DS1EDIT_RENDERER_AUTO, NULL));
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU, render_select_resolve(42, "llvmpipe"));
}

void test_active_defaults_to_gpu_and_can_be_set(void)
{
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU, render_select_active());
   render_select_set_active(DS1EDIT_RENDERER_SOFTWARE);
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_SOFTWARE, render_select_active());
   render_select_set_active(DS1EDIT_RENDERER_AUTO);      /* not a concrete renderer */
   TEST_ASSERT_EQUAL_INT(DS1EDIT_RENDERER_GPU, render_select_active());
}

/* preview.c draws the GPU map passes (and the out-of-bounds sprites) only when
   this is true; the software compositor draws both itself. */
void test_gpu_draws_the_map_only_on_the_gpu_path(void)
{
   render_select_set_active(DS1EDIT_RENDERER_GPU);
   TEST_ASSERT_TRUE(render_select_gpu_draws_map());
   render_select_set_active(DS1EDIT_RENDERER_SOFTWARE);
   TEST_ASSERT_FALSE(render_select_gpu_draws_map());
   render_select_set_active(DS1EDIT_RENDERER_GPU);
}

void test_hud_label_names_the_renderer_and_auto(void)
{
   TEST_ASSERT_EQUAL_STRING("render=sw", render_select_hud_label(DS1EDIT_RENDERER_SOFTWARE,
                                                                 DS1EDIT_RENDERER_SOFTWARE));
   TEST_ASSERT_EQUAL_STRING("render=gpu", render_select_hud_label(DS1EDIT_RENDERER_GPU,
                                                                  DS1EDIT_RENDERER_GPU));
   TEST_ASSERT_EQUAL_STRING("auto->sw", render_select_hud_label(DS1EDIT_RENDERER_AUTO,
                                                                DS1EDIT_RENDERER_SOFTWARE));
   TEST_ASSERT_EQUAL_STRING("auto->gpu", render_select_hud_label(DS1EDIT_RENDERER_AUTO,
                                                                 DS1EDIT_RENDERER_GPU));
}

int main(void)
{
   UNITY_BEGIN();
   RUN_TEST(test_parse_accepts_the_three_values_in_any_case_with_spaces);
   RUN_TEST(test_parse_rejects_everything_else);
   RUN_TEST(test_names);
   RUN_TEST(test_hud_label_names_the_renderer_and_auto);
   RUN_TEST(test_software_devices_are_recognised);
   RUN_TEST(test_resolve);
   RUN_TEST(test_active_defaults_to_gpu_and_can_be_set);
   RUN_TEST(test_gpu_draws_the_map_only_on_the_gpu_path);
   return UNITY_END();
}
