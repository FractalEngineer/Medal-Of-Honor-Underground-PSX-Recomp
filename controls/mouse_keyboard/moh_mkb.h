#pragma once

#include <stdint.h>

typedef struct MohuMkbMouse {
    double pending_x, pending_y;
} MohuMkbMouse;

void mohu_mkb_mouse_reset(MohuMkbMouse* mouse);
void mohu_mkb_mouse_motion(MohuMkbMouse* mouse, double dx, double dy);
int mohu_mkb_pump_local_mouse(void);
/* Consume displacement once at the owned simulation update, in Q16 native
 * angle units. Positive mouse Y looks down (negative native pitch). */
void mohu_mkb_mouse_take(MohuMkbMouse* mouse, int64_t* yaw, int64_t* pitch);
void mohu_mkb_mouse_take_scaled(MohuMkbMouse* mouse, double gain,
                                int64_t* yaw, int64_t* pitch);
/* Read the displacement a native update would consume without consuming it.
 * A render preview must never own or clear the authoritative input stream. */
int mohu_mkb_mouse_peek_scaled(const MohuMkbMouse* mouse, double gain,
                               int64_t* yaw, int64_t* pitch);
/* Unmounted preview using the same wrap and pitch limits as native input. */
int mohu_mkb_mouse_preview_angles(const MohuMkbMouse* mouse, double gain,
                                  int32_t pitch, int32_t yaw,
                                  int32_t* next_pitch, int32_t* next_yaw);
/* Native camera rows use scales 2, 5/4, 2. Preserve fractional Q16 pose. */
void mohu_mkb_view_matrix(int32_t pitch, int32_t yaw, const int32_t eye[3],
                          int16_t rotation[9], int32_t translation[3]);
void mohu_mkb_screen_centre(uint32_t width, uint32_t height, int16_t out[2]);
void mohu_mkb_forward(int32_t pitch, int32_t yaw, double forward[3]);
int mohu_mkb_center_target(const int32_t eye[3], const int32_t target[3],
                           int32_t pitch, int32_t yaw, int32_t out[3]);
int mohu_mkb_shot_matrix(const int32_t origin[3], const int32_t target[3],
                         int16_t rotation[9]);
int mohu_mkb_zoom_supported(unsigned weapon);
double mohu_mkb_zoom_step(double amount, int held);
double mohu_mkb_zoom_ease(double amount);
void mohu_mkb_angles(int32_t pitch, int32_t yaw, int64_t dp, int64_t dy,
                     int32_t* next_pitch, int32_t* next_yaw);
int32_t mohu_mkb_mounted_yaw(int32_t current, int32_t anchor, int64_t delta, int limit);
int mohu_mkb_mounted_pitch(int32_t center, int32_t x, int32_t z,
                           int narrow, int32_t pitch, int32_t* next_target, int32_t* applied);

void mohu_mkb_stick_pair(int left, int right, int up, int down,
                         uint8_t* lx, uint8_t* ly);

uint16_t mohu_mkb_action_aliases(uint16_t buttons, int enter, int backspace,
                                 int alternate_square);
int mohu_mkb_weapon_slot(const int16_t* reserve, const int16_t* clip, const uint16_t* flags,
                         unsigned count, unsigned current,
                         int direction, int requested);
uint16_t mohu_mkb_menu_buttons(uint16_t buttons, int left, int right, int up,
                               int down, int confirm, int back);
