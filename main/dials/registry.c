// 表盘注册表。加表盘：新建一个 dials/xxx.c 导出 dial_t，在下面对应模式的表里加一行。
#include "app.h"
#include "uk.h"

extern const dial_t dial_moto_pixel, dial_moto_radar, dial_moto_eco, dial_moto_arcs, dial_moto_weather,
    dial_moto_music;

// 天气、音乐是侧页（主页往左滑是天气、往右滑是音乐）。pixel 排第一，
// 天气紧跟在它右边，音乐放在表尾（往右滑绕回来就是它）。
extern const dial_t dial_moto_fullring;
extern const dial_t dial_moto_history;
extern const dial_t dial_moto_wire;
extern const dial_t dial_moto_bms;
extern const dial_t dial_moto_cells;
extern const dial_t dial_moto_map;
extern const dial_t dial_moto_darkmap;
extern const dial_t dial_moto_lightmap;
extern const dial_t dial_moto_gps;
extern const dial_t dial_moto_ringmap;
extern const dial_t dial_moto_hud;
extern const dial_t dial_moto_cockpit, dial_car_cockpit;
static const dial_t *const moto[] = {
    &dial_moto_pixel,
    &dial_moto_weather,
    &dial_moto_radar,
    &dial_moto_eco,
    &dial_moto_arcs,
    &dial_moto_fullring,
    &dial_moto_history,
    &dial_moto_wire,
    &dial_moto_bms,
    &dial_moto_cells,
    &dial_moto_map,
    &dial_moto_darkmap,
    &dial_moto_lightmap,
    &dial_moto_gps,
    &dial_moto_music,
    &dial_moto_ringmap,   // 加在表尾：已存的表盘列表按注册序号记，中间插会错位
    &dial_moto_hud,
    &dial_moto_cockpit,
};

extern const dial_t dial_bike_grid, dial_bike_cards, dial_bike_turn, dial_bike_trip;

extern const dial_t dial_bike_graph;
extern const dial_t dial_bike_climb;
extern const dial_t dial_bike_workout;
extern const dial_t dial_bike_segment;
extern const dial_t dial_bike_coach;
static const dial_t *const bike[] = {
    &dial_bike_grid,
    &dial_bike_cards,
    &dial_bike_turn,
    &dial_bike_trip,
    &dial_bike_graph,
    &dial_bike_climb,
    &dial_bike_workout,
    &dial_bike_segment,
    &dial_bike_coach,
};

extern const dial_t dial_car_black, dial_car_needle, dial_car_sweep, dial_car_liquid, dial_car_split,
    dial_car_ring, dial_car_lcd, dial_car_triring, dial_car_white, dial_car_rotor;

extern const dial_t dial_car_bigspeed;
extern const dial_t dial_car_minimal;
extern const dial_t dial_car_colorring;
extern const dial_t dial_car_analog;
extern const dial_t dial_car_nightspeed;
extern const dial_t dial_car_nightclock;
extern const dial_t dial_car_chrono;
extern const dial_t dial_car_subdial;
extern const dial_t dial_car_sixscale;
extern const dial_t dial_car_orangearc;
extern const dial_t dial_car_fuelring;
extern const dial_t dial_car_digiclock;
extern const dial_t dial_car_bluearc;
extern const dial_t dial_car_thickgreen;
extern const dial_t dial_car_dualscale;
extern const dial_t dial_car_dots;
extern const dial_t dial_car_bars;
extern const dial_t dial_car_warn;
extern const dial_t dial_car_compassclock;
extern const dial_t dial_car_whiteface;
extern const dial_t dial_car_dense;
extern const dial_t dial_car_rainbow;
extern const dial_t dial_car_bluerpm;
extern const dial_t dial_car_pointer;
extern const dial_t dial_car_burst;
extern const dial_t dial_car_radialclock;
extern const dial_t dial_car_infinity;
extern const dial_t dial_car_limit;
extern const dial_t dial_car_slant;
extern const dial_t dial_car_powerbar;
extern const dial_t dial_car_led;
extern const dial_t dial_car_fill;
extern const dial_t dial_car_glow;
extern const dial_t dial_car_band;
extern const dial_t dial_car_starry;
extern const dial_t dial_car_pixelbpm;
extern const dial_t dial_car_planet;
extern const dial_t dial_car_wheel;
extern const dial_t dial_car_spotlight;
extern const dial_t dial_car_gtarget;
extern const dial_t dial_car_compass;
extern const dial_t dial_car_cabin;
extern const dial_t dial_car_park;
extern const dial_t dial_car_ptires;
extern const dial_t dial_car_sticker;
extern const dial_t dial_car_graffiti;
extern const dial_t dial_car_sunmoon;
extern const dial_t dial_car_racetrack;
extern const dial_t dial_car_wave;
extern const dial_t dial_car_gcross;
extern const dial_t dial_car_road;
extern const dial_t dial_car_confetti;
extern const dial_t dial_car_gbullseye;
extern const dial_t dial_car_gforce;
extern const dial_t dial_car_tires;
extern const dial_t dial_car_pixelsunset;
extern const dial_t dial_car_skin;
extern const dial_t dial_car_camo;
extern const dial_t dial_car_spectrum;
extern const dial_t dial_car_waveclock;
extern const dial_t dial_car_junction;
static const dial_t *const car[] = {
    &dial_car_black,
    &dial_car_needle,
    &dial_car_sweep,
    &dial_car_liquid,
    &dial_car_split,
    &dial_car_ring,
    &dial_car_lcd,
    &dial_car_triring,
    &dial_car_white,
    &dial_car_rotor,
    &dial_car_bigspeed,
    &dial_car_minimal,
    &dial_car_colorring,
    &dial_car_analog,
    &dial_car_nightspeed,
    &dial_car_nightclock,
    &dial_car_chrono,
    &dial_car_subdial,
    &dial_car_sixscale,
    &dial_car_orangearc,
    &dial_car_fuelring,
    &dial_car_digiclock,
    &dial_car_bluearc,
    &dial_car_thickgreen,
    &dial_car_dualscale,
    &dial_car_dots,
    &dial_car_bars,
    &dial_car_warn,
    &dial_car_compassclock,
    &dial_car_whiteface,
    &dial_car_dense,
    &dial_car_rainbow,
    &dial_car_bluerpm,
    &dial_car_pointer,
    &dial_car_burst,
    &dial_car_radialclock,
    &dial_car_infinity,
    &dial_car_limit,
    &dial_car_slant,
    &dial_car_powerbar,
    &dial_car_led,
    &dial_car_fill,
    &dial_car_glow,
    &dial_car_band,
    &dial_car_starry,
    &dial_car_pixelbpm,
    &dial_car_planet,
    &dial_car_wheel,
    &dial_car_spotlight,
    &dial_car_gtarget,
    &dial_car_compass,
    &dial_car_cabin,
    &dial_car_park,
    &dial_car_ptires,
    &dial_car_sticker,
    &dial_car_graffiti,
    &dial_car_sunmoon,
    &dial_car_racetrack,
    &dial_car_wave,
    &dial_car_gcross,
    &dial_car_road,
    &dial_car_confetti,
    &dial_car_gbullseye,
    &dial_car_gforce,
    &dial_car_tires,
    &dial_car_pixelsunset,
    &dial_car_skin,
    &dial_car_camo,
    &dial_car_spectrum,
    &dial_car_waveclock,
    &dial_car_junction,
    &dial_car_cockpit,
};

#define N(a) (int)(sizeof(a) / sizeof(a[0]))

// 顺序和 ride_mode_t 一致
const app_t g_apps[] = {
    {"摩托", UK_MOTO, moto, N(moto)},
    {"自行车", UK_BIKE, bike, N(bike)},
    {"汽车", UK_CAR, car, N(car)},
};
const int g_app_count = N(g_apps);
