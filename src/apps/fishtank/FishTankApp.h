#ifndef FISH_APP_H
#define FISH_APP_H

#include <Arduino.h>
#include <Preferences.h>
#include <math.h>
#include "lvgl.h"

LV_IMG_DECLARE(background); 

enum Species {
    SPECIES_FISH = 0,
    SPECIES_JELLYFISH = 1,
    SPECIES_SEAHORSE = 2
};

struct FishData {
    lv_obj_t * container;
    lv_obj_t * body;
    lv_obj_t * part_a; 
    lv_obj_t * part_b; 
    lv_obj_t * part_c; 
    lv_obj_t * part_d; 
    lv_obj_t * eye;
    lv_obj_t * pupil;

    Species species;
    float x, y;
    float tx, ty;     
    float speed;
    bool facing_right;
    
    int base_w, base_h;
    int anim_base_size;
    float anim_tick;
    float anim_speed;
};

int fish_zoom = 256; 
int fish_count = 1;
String last_fed_date = "";
FishData fishes[11]; 
lv_obj_t *fishtank_screen = NULL;
lv_timer_t *fish_master_timer = NULL;

// --- 7-Segment Clock Logic ---
struct SevenSegmentDigit {
    lv_obj_t * segs[7];
};

SevenSegmentDigit clock_h1, clock_h2, clock_m1, clock_m2;
bool clock_initialized = false;

const uint8_t seg_map[10][7] = {
    // A, B, C, D, E, F, G
    {1, 1, 1, 1, 1, 1, 0}, // 0
    {0, 1, 1, 0, 0, 0, 0}, // 1
    {1, 1, 0, 1, 1, 0, 1}, // 2
    {1, 1, 1, 1, 0, 0, 1}, // 3
    {0, 1, 1, 0, 0, 1, 1}, // 4
    {1, 0, 1, 1, 0, 1, 1}, // 5
    {1, 0, 1, 1, 1, 1, 1}, // 6
    {1, 1, 1, 0, 0, 0, 0}, // 7
    {1, 1, 1, 1, 1, 1, 1}, // 8
    {1, 1, 1, 1, 0, 1, 1}  // 9
};

void deinit_fish_app() {
  if (fish_master_timer != NULL) {
      lv_timer_del(fish_master_timer);
      fish_master_timer = NULL;
  }
  if (fishtank_screen != NULL) {
    lv_obj_del(fishtank_screen); 
    fishtank_screen = NULL;
  }
  clock_initialized = false;
}

void process_fish_feeding(String currentDate) {
  Preferences prefs;
  prefs.begin("fishtank", false);

  last_fed_date = prefs.getString("last_fed", "");
  fish_zoom = prefs.getInt("zoom", 256);
  fish_count = prefs.getInt("count", 1);

  if (currentDate != last_fed_date && currentDate != "") {
    fish_zoom += 30;
    if (fish_zoom >= 512) {
      fish_zoom = 256;
      if (fish_count < 11) fish_count++; 
    }
    prefs.putString("last_fed", currentDate);
    prefs.putInt("zoom", fish_zoom);
    prefs.putInt("count", fish_count);
  }
  prefs.end();
}

// --- Segment Builders ---
lv_obj_t * create_segment(lv_obj_t * parent, int x, int y, int w, int h) {
    lv_obj_t * seg = lv_obj_create(parent);
    lv_obj_remove_style_all(seg);
    lv_obj_set_size(seg, w, h);
    lv_obj_align(seg, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_set_style_bg_color(seg, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_radius(seg, 6, 0); // Rounded pills
    return seg;
}

void create_7seg_digit(lv_obj_t * parent, int offset_x, int offset_y, SevenSegmentDigit * digit) {
    lv_obj_t * container = lv_obj_create(parent);
    lv_obj_remove_style_all(container);
    lv_obj_set_size(container, 60, 120);
    lv_obj_align(container, LV_ALIGN_CENTER, offset_x, offset_y);

    // Meticulously calculated to prevent any corner overlapping
    digit->segs[0] = create_segment(container, 12, 0, 36, 12);   // A (Top)
    digit->segs[1] = create_segment(container, 48, 12, 12, 42);  // B (Top Right)
    digit->segs[2] = create_segment(container, 48, 66, 12, 42);  // C (Bot Right)
    digit->segs[3] = create_segment(container, 12, 108, 36, 12); // D (Bottom)
    digit->segs[4] = create_segment(container, 0, 66, 12, 42);   // E (Bot Left)
    digit->segs[5] = create_segment(container, 0, 12, 12, 42);   // F (Top Left)
    digit->segs[6] = create_segment(container, 12, 54, 36, 12);  // G (Middle)
}

void update_digit(SevenSegmentDigit * digit, int val) {
    for(int i = 0; i < 7; i++) {
        if(digit->segs[i] != NULL) {
            // Set active segments to bright, inactive to a faint "ghost" outline
            lv_obj_set_style_bg_opa(digit->segs[i], seg_map[val][i] ? 180 : 15, 0);
        }
    }
}

// Update this from your main loop/RTC logic
void update_fishtank_time(int hours, int minutes) {
    if (!clock_initialized) return;
    
    update_digit(&clock_h1, hours / 10);
    update_digit(&clock_h2, hours % 10);
    update_digit(&clock_m1, minutes / 10);
    update_digit(&clock_m2, minutes % 10);
}

void create_bubble(lv_obj_t * parent, int start_x, int start_y, int size, int speed_ms) {
    lv_obj_t * bubble = lv_obj_create(parent);
    lv_obj_remove_style_all(bubble);
    lv_obj_set_size(bubble, size, size);
    lv_obj_set_style_border_color(bubble, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(bubble, 2, 0);
    lv_obj_set_style_border_opa(bubble, 120, 0); 
    lv_obj_set_style_radius(bubble, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(bubble, LV_ALIGN_TOP_LEFT, start_x, start_y);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bubble);
    lv_anim_set_values(&a, start_y, start_y - 250);
    lv_anim_set_time(&a, speed_ms);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_y);
    lv_anim_start(&a);
}

void set_creature_direction(int index, bool right) {
    FishData &f = fishes[index];
    f.facing_right = right;
    int w = f.base_w;
    int h = f.base_h;
    
    if (f.species == SPECIES_FISH) {
        if (right) {
            lv_obj_align(f.body, LV_ALIGN_RIGHT_MID, 0, 0);
            lv_obj_align(f.part_a, LV_ALIGN_RIGHT_MID, -(w * 0.65), 0); 
            lv_obj_align(f.part_b, LV_ALIGN_TOP_MID, w * 0.1, 0);       
            lv_obj_align(f.part_c, LV_ALIGN_BOTTOM_MID, w * 0.1, 0);    
            lv_obj_align(f.eye, LV_ALIGN_TOP_RIGHT, -w * 0.15, h * 0.15);
            lv_obj_align(f.pupil, LV_ALIGN_RIGHT_MID, -2, 0);
        } else {
            lv_obj_align(f.body, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_align(f.part_a, LV_ALIGN_LEFT_MID, w * 0.65, 0); 
            lv_obj_align(f.part_b, LV_ALIGN_TOP_MID, -w * 0.1, 0);
            lv_obj_align(f.part_c, LV_ALIGN_BOTTOM_MID, -w * 0.1, 0);
            lv_obj_align(f.eye, LV_ALIGN_TOP_LEFT, w * 0.15, h * 0.15);
            lv_obj_align(f.pupil, LV_ALIGN_LEFT_MID, 2, 0);
        }
    } 
    else if (f.species == SPECIES_SEAHORSE) {
        if (right) {
            lv_obj_align(f.body, LV_ALIGN_BOTTOM_MID, 0, -h * 0.1);
            lv_obj_align(f.part_a, LV_ALIGN_BOTTOM_MID, 0, -h * 0.45);        
            lv_obj_align(f.part_b, LV_ALIGN_BOTTOM_MID, w * 0.35, -h * 0.5);  
            lv_obj_align(f.part_c, LV_ALIGN_BOTTOM_LEFT, w * 0.1, -h * 0.05); 
            lv_obj_align(f.part_d, LV_ALIGN_BOTTOM_RIGHT, -w * 0.4, -h * 0.2); 
            lv_obj_align(f.eye, LV_ALIGN_TOP_RIGHT, -w * 0.1, w * 0.1);
            lv_obj_align(f.pupil, LV_ALIGN_RIGHT_MID, -1, 0);
        } else {
            lv_obj_align(f.body, LV_ALIGN_BOTTOM_MID, 0, -h * 0.1);
            lv_obj_align(f.part_a, LV_ALIGN_BOTTOM_MID, 0, -h * 0.45); 
            lv_obj_align(f.part_b, LV_ALIGN_BOTTOM_MID, -w * 0.35, -h * 0.5); 
            lv_obj_align(f.part_c, LV_ALIGN_BOTTOM_RIGHT, -w * 0.1, -h * 0.05); 
            lv_obj_align(f.part_d, LV_ALIGN_BOTTOM_LEFT, w * 0.4, -h * 0.2); 
            lv_obj_align(f.eye, LV_ALIGN_TOP_LEFT, w * 0.1, w * 0.1); 
            lv_obj_align(f.pupil, LV_ALIGN_LEFT_MID, 1, 0);
        }
    }
}

void create_creature(int index, bool is_parent, int scale_pct, Species species) {
    FishData &f = fishes[index];
    f.species = species;
    f.container = lv_obj_create(fishtank_screen);
    lv_obj_remove_style_all(f.container);
    
    f.part_a = NULL; f.part_b = NULL; f.part_c = NULL; f.part_d = NULL;
    f.eye = NULL; f.pupil = NULL;

    int max_w = lv_disp_get_hor_res(NULL) - 60;
    int max_h = lv_disp_get_ver_res(NULL) - 60;
    f.x = 20 + rand() % (max_w > 0 ? max_w : 200);
    f.y = 20 + rand() % (max_h > 0 ? max_h : 140);
    f.tx = f.x;
    f.ty = f.y;
    f.anim_tick = rand() % 100;

    if (species == SPECIES_FISH) {
        int w = (50 * scale_pct) / 100;
        int h = (25 * scale_pct) / 100;
        f.base_w = w; f.base_h = h; f.anim_base_size = w * 0.35;
        f.speed = is_parent ? 1.0 : 1.6;
        f.anim_speed = is_parent ? 0.2 : 0.3;
        
        lv_obj_set_size(f.container, w, h);
        lv_color_t color_main = lv_color_hex(0xFF7B00); 
        lv_color_t color_accent = lv_color_hex(0xFFB300);

        f.part_a = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.part_a);
        lv_obj_set_height(f.part_a, h * 0.7);
        lv_obj_set_style_bg_color(f.part_a, color_accent, 0);
        lv_obj_set_style_bg_opa(f.part_a, 255, 0);
        lv_obj_set_style_radius(f.part_a, 8, 0);

        f.part_b = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.part_b);
        lv_obj_set_size(f.part_b, w * 0.35, h * 0.3);
        lv_obj_set_style_bg_color(f.part_b, color_accent, 0);
        lv_obj_set_style_bg_opa(f.part_b, 255, 0);
        lv_obj_set_style_radius(f.part_b, 5, 0);
        
        f.part_c = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.part_c);
        lv_obj_set_size(f.part_c, w * 0.35, h * 0.3);
        lv_obj_set_style_bg_color(f.part_c, color_accent, 0);
        lv_obj_set_style_bg_opa(f.part_c, 255, 0);
        lv_obj_set_style_radius(f.part_c, 5, 0);

        f.body = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.body);
        lv_obj_set_size(f.body, w * 0.75, h);
        lv_obj_set_style_bg_color(f.body, color_main, 0);
        lv_obj_set_style_bg_opa(f.body, 255, 0);
        lv_obj_set_style_radius(f.body, LV_RADIUS_CIRCLE, 0);

    } 
    else if (species == SPECIES_JELLYFISH) {
        int w = (50 * scale_pct) / 100;
        int h = (60 * scale_pct) / 100;
        f.base_w = w; f.base_h = h; f.anim_base_size = w;
        f.speed = 0.6; 
        f.anim_speed = 0.1;
        
        lv_obj_set_size(f.container, w, h);
        lv_color_t color_main = lv_color_hex(0xFF66FF);

        f.part_a = lv_obj_create(f.container);
        f.part_b = lv_obj_create(f.container);
        f.part_c = lv_obj_create(f.container);
        lv_obj_t* tentacles[] = {f.part_a, f.part_b, f.part_c};
        
        for (int i=0; i<3; i++) {
            lv_obj_remove_style_all(tentacles[i]);
            lv_obj_set_size(tentacles[i], w * 0.15, h * 0.6);
            lv_obj_set_style_bg_color(tentacles[i], color_main, 0);
            lv_obj_set_style_bg_opa(tentacles[i], 150, 0);
            lv_obj_set_style_radius(tentacles[i], LV_RADIUS_CIRCLE, 0);
            lv_obj_align(tentacles[i], LV_ALIGN_BOTTOM_MID, (i - 1) * (w * 0.25), 0);
        }

        f.body = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.body);
        lv_obj_set_size(f.body, w, h * 0.6);
        lv_obj_set_style_bg_color(f.body, color_main, 0);
        lv_obj_set_style_bg_opa(f.body, 200, 0);
        lv_obj_set_style_radius(f.body, LV_RADIUS_CIRCLE, 0);
        lv_obj_align(f.body, LV_ALIGN_TOP_MID, 0, 0);
    }
    else if (species == SPECIES_SEAHORSE) {
        int w = (40 * scale_pct) / 100;
        int h = (80 * scale_pct) / 100;
        f.base_w = w; f.base_h = h; f.anim_base_size = h;
        f.speed = 0.8;
        f.anim_speed = 0.15;
        
        lv_obj_set_size(f.container, w, h);
        lv_color_t color_main = lv_color_hex(0x00FF88); 

        f.body = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.body);
        lv_obj_set_size(f.body, w * 0.6, h * 0.5);
        lv_obj_set_style_bg_color(f.body, color_main, 0);
        lv_obj_set_style_bg_opa(f.body, 255, 0);
        lv_obj_set_style_radius(f.body, LV_RADIUS_CIRCLE, 0);

        f.part_a = lv_obj_create(f.container); 
        lv_obj_remove_style_all(f.part_a);
        lv_obj_set_size(f.part_a, w * 0.7, w * 0.7);
        lv_obj_set_style_bg_color(f.part_a, color_main, 0);
        lv_obj_set_style_bg_opa(f.part_a, 255, 0);
        lv_obj_set_style_radius(f.part_a, LV_RADIUS_CIRCLE, 0);

        f.part_b = lv_obj_create(f.container); 
        lv_obj_remove_style_all(f.part_b);
        lv_obj_set_size(f.part_b, w * 0.4, h * 0.1);
        lv_obj_set_style_bg_color(f.part_b, color_main, 0);
        lv_obj_set_style_bg_opa(f.part_b, 255, 0);
        lv_obj_set_style_radius(f.part_b, LV_RADIUS_CIRCLE, 0);

        f.part_c = lv_obj_create(f.container);
        lv_obj_remove_style_all(f.part_c);
        lv_obj_set_size(f.part_c, w * 0.4, w * 0.4);
        lv_obj_set_style_bg_color(f.part_c, color_main, 0);
        lv_obj_set_style_bg_opa(f.part_c, 255, 0);
        lv_obj_set_style_radius(f.part_c, LV_RADIUS_CIRCLE, 0);
        
        f.part_d = lv_obj_create(f.container); 
        lv_obj_remove_style_all(f.part_d);
        lv_obj_set_height(f.part_d, h * 0.3);
        lv_obj_set_style_bg_color(f.part_d, color_main, 0);
        lv_obj_set_style_bg_opa(f.part_d, 255, 0);
        lv_obj_set_style_radius(f.part_d, 5, 0);
    }

    if (species != SPECIES_JELLYFISH) {
        f.eye = lv_obj_create(f.species == SPECIES_FISH ? f.body : f.part_a);
        lv_obj_remove_style_all(f.eye);
        lv_obj_set_size(f.eye, f.base_w * 0.18, f.base_w * 0.18);
        lv_obj_set_style_bg_color(f.eye, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(f.eye, 255, 0);
        lv_obj_set_style_radius(f.eye, LV_RADIUS_CIRCLE, 0);
        
        f.pupil = lv_obj_create(f.eye);
        lv_obj_remove_style_all(f.pupil);
        lv_obj_set_size(f.pupil, f.base_w * 0.08, f.base_w * 0.08);
        lv_obj_set_style_bg_color(f.pupil, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(f.pupil, 255, 0);
        lv_obj_set_style_radius(f.pupil, LV_RADIUS_CIRCLE, 0);
    }

    set_creature_direction(index, true); 
}

void fish_master_timer_cb(lv_timer_t * timer) {
    int max_w = lv_disp_get_hor_res(NULL);
    int max_h = lv_disp_get_ver_res(NULL);

    for(int i = 0; i < fish_count; i++) {
        FishData &f = fishes[i];
        if (!f.container) continue;

        float dx = f.tx - f.x;
        float dy = f.ty - f.y;
        float dist = sqrt(dx * dx + dy * dy);
        
        if (dist < 5.0) {
            f.tx = 20 + (rand() % (max_w > 60 ? max_w - 60 : 200));
            if (f.species == SPECIES_JELLYFISH) {
                f.tx = f.x + ((rand() % 40) - 20); 
                f.ty = 20 + (rand() % (max_h > 60 ? max_h - 60 : 200));
            } else {
                f.ty = f.y + ((rand() % 40) - 20);
                if (f.ty < 20) f.ty = 20;
                if (f.ty > max_h - 40) f.ty = max_h - 40;
            }
            
            bool new_dir = f.tx > f.x;
            if (new_dir != f.facing_right) {
                set_creature_direction(i, new_dir);
            }
        } else {
            f.x += (dx / dist) * f.speed;
            f.y += (dy / dist) * f.speed;
            lv_obj_set_pos(f.container, (int)f.x, (int)f.y);
        }

        f.anim_tick += f.anim_speed;
        if (f.species == SPECIES_FISH) {
            int wag_w = f.anim_base_size - abs(sin(f.anim_tick) * (f.anim_base_size * 0.6));
            lv_obj_set_width(f.part_a, wag_w);
        } 
        else if (f.species == SPECIES_JELLYFISH) {
            int pulse_w = f.anim_base_size - abs(sin(f.anim_tick) * (f.anim_base_size * 0.2));
            lv_obj_set_width(f.body, pulse_w);
        }
        else if (f.species == SPECIES_SEAHORSE) {
            int bob_y = f.y + (sin(f.anim_tick) * 4);
            lv_obj_set_y(f.container, bob_y);
            
            if (f.part_d) {
                int fin_w = (f.base_w * 0.3) - abs(sin(f.anim_tick * 1.5) * (f.base_w * 0.25));
                lv_obj_set_width(f.part_d, fin_w);
            }
        }
    }
}

void init_fish_app(String currentDateString) {
  deinit_fish_app();
  process_fish_feeding(currentDateString);

  fishtank_screen = lv_obj_create(NULL);
  lv_obj_clear_flag(fishtank_screen, LV_OBJ_FLAG_SCROLLABLE);

  // 1. Draw Background First
  lv_obj_t *ship_bg = lv_img_create(fishtank_screen);
  lv_img_set_src(ship_bg, &background);
  lv_obj_align(ship_bg, LV_ALIGN_CENTER, 0, 0);

  // 2. Draw 7-Segment Clock (Width nicely distributed across the 320px screen)
  create_7seg_digit(fishtank_screen, -110, 0, &clock_h1);
  create_7seg_digit(fishtank_screen, -40, 0, &clock_h2);
  
  // Colon Dots
  lv_obj_t * dot_top = create_segment(fishtank_screen, 0, 0, 12, 12);
  lv_obj_align(dot_top, LV_ALIGN_CENTER, 0, -20);
  lv_obj_set_style_bg_opa(dot_top, 180, 0);
  
  lv_obj_t * dot_bot = create_segment(fishtank_screen, 0, 0, 12, 12);
  lv_obj_align(dot_bot, LV_ALIGN_CENTER, 0, 20);
  lv_obj_set_style_bg_opa(dot_bot, 180, 0);

  create_7seg_digit(fishtank_screen, 40, 0, &clock_m1);
  create_7seg_digit(fishtank_screen, 110, 0, &clock_m2);
  clock_initialized = true;

  // Initialize clock out of the gate with blank 0s
  update_fishtank_time(0, 0);

  // 3. Draw Bubbles and Fish 
  create_bubble(fishtank_screen, 40, 300, 8, 4000);
  create_bubble(fishtank_screen, 180, 320, 12, 5500);
  create_bubble(fishtank_screen, 260, 280, 6, 3000);

  fish_count = 3; 
  int parent_scale = (fish_zoom * 100) / 256;
  
  create_creature(0, true, parent_scale, SPECIES_FISH);
  create_creature(1, false, 100, SPECIES_JELLYFISH);
  create_creature(2, false, 100, SPECIES_SEAHORSE);

  fish_master_timer = lv_timer_create(fish_master_timer_cb, 30, NULL);
  lv_disp_load_scr(fishtank_screen);
}

void trigger_eating() { /* Optional expansion */ }
void stop_eating() { /* Optional expansion */ }

#endif