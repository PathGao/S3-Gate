#include "phone_apply.h"
#include <string.h>

// 退出导航（C）或断开时清掉导航附加元素
void phone_nav_reset(ride_state_t *s)
{
    s->nav_active = false;
    s->nav_ring = 0;
    s->nav_ring_has_exit = false;
    s->cam_limit = 0;
    s->lanes.n = 0;
    s->trip_on = false;
    motonav_prog_reset(&s->prog);
    s->light_dist_m = -1;
    s->reroute_ms = 0;
    s->faster_ms = 0;
    s->gps_weak = false;
    s->traf.n = 0;
    s->cams.n = 0;
    s->cruise = false;
    s->wp_ms = 0;
    s->nav_alive_ms = 0;
}

void phone_apply(ride_state_t *s, const mn_msg_t *m, int64_t now)
{
    s->phone_msg_ms = now;
    switch (m->kind) {
    case MN_NAV:
        // 导航中变成到达：记时间，到达页逐字打出行程统计；到达后又开始新导航：行程进度从头算
        if (m->dir == 'A' && s->nav_active && s->nav_dir != 'A') {
            s->arrive_ms = now;
            s->faster_ms = 0;   // 到了：更快路线提示收起
        }
        if (m->dir != 'A' && s->nav_active && s->nav_dir == 'A') motonav_prog_reset(&s->prog);
        s->cruise = false;   // 开始算路导航：巡航结束
        s->nav_active = true;
        s->nav_dir = m->dir;
        s->nav_dist_m = m->dist_m;
        s->nav_has_angle = m->has_angle;
        s->nav_angle = m->angle;
        break;
    case MN_CLEAR:
        phone_nav_reset(s);
        break;
    case MN_POS:
        s->pos_ok = true;
        s->pos_frame = m->frame;
        s->pos_x = m->x_dm / 10.0f;
        s->pos_y = m->y_dm / 10.0f;
        s->pos_hdg = m->hdg;
        break;   // #p 的最后一个字段也是车速：车速由调用方按来源仲裁
    case MN_LIMIT:
        s->cam_limit = m->limit;
        s->cam_limit_dist_m = m->limit_dist;
        break;
    case MN_LANES:
        s->lanes = m->lanes;
        break;
    case MN_TRIP:
        s->trip_on = m->trip_ok;
        if (m->trip_ok) {
            s->trip_remain_m = m->remain_m;
            s->trip_eta = m->eta_hhmm;
            s->trip_lights = m->lights;
            motonav_prog_feed(&s->prog, m->remain_m, now);
        }
        break;
    case MN_LIGHT:
        s->light_dist_m = m->light_m;
        break;
    case MN_REROUTE:
        s->reroute_ms = m->on ? now : 0;
        if (m->on) s->faster_ms = 0;
        break;
    case MN_FASTER:
        s->faster_min = m->faster_min;
        s->faster_ms = m->faster_min >= 0 ? now : 0;
        break;
    case MN_GPS_WEAK:
        s->gps_weak = m->on;
        break;
    case MN_TRAFFIC:
        s->traf = m->traf;
        break;
    case MN_CAMS:
        s->cams = m->cams;
        break;
    case MN_STATS:
        s->stat_m = m->stat_m;
        s->stat_min = m->stat_min;
        s->stat_max_kmh = m->stat_max_kmh;
        s->stat_ms = now;
        break;
    case MN_PROG:
        s->prog_on = m->on;
        break;
    case MN_WEATHER:
        s->wx_have = true;
        s->wx_ms = now;
        s->wx = m->weather;
        break;
    case MN_WX:
        s->wx_extra = true;
        s->wx2 = m->wx;
        break;
    case MN_WX_RESET:
        s->wx_have = false;
        s->wx_extra = false;
        break;
    case MN_MUSIC:
        s->music_have = m->music_have;
        s->music_playing = m->music_playing;
        s->music_actions = m->music_actions;
        break;
    case MN_MUSIC_ACK:
        s->music_ack = m->ack;
        s->music_ack_ms = now;
        break;
    case MN_CALL:
        if (m->on) {
            if (!s->call_on) s->call_ms = now;
            s->call_seen_ms = now;
            memcpy(s->call_num, m->call_num, sizeof s->call_num);
        }
        s->call_on = m->on;
        break;
    case MN_NIGHT:
        s->night_known = true;
        s->night_phone = m->on;
        break;
    case MN_BRIGHT:
        s->phone_bri = m->bright;
        break;
    case MN_WAYPOINT:
        if (s->nav_active) s->wp_ms = now;   // 不在导航时的 #J 不放特效
        break;
    case MN_CLEAN:
        s->map_clean = m->on;
        break;
    case MN_CURVE:
        s->map_curve = m->on;
        break;
    case MN_CRUISE:
        // 巡航（G6）：不进导航态（表盘不画箭头、距离、路线），只记巡航，
        // 地图表盘照画电子眼、限速，底部标「巡航」。关巡航时如果没有在导航，顺手清掉电子眼和限速
        if (m->on && s->nav_active) break;   // 正在算路导航时不进巡航（App 不会这样发）
        s->cruise = m->on;
        if (!m->on && !s->nav_active) {
            s->cam_limit = 0;
            s->cams.n = 0;
            s->light_dist_m = -1;
        }
        break;
    default:
        break;
    }
}

