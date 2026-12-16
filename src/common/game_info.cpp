#include "app/app.h"
#include "app/keys.h"
#include "app/menu.h"
#include "core/input.h"
#include "../fps60/fps60.h"
#include "../cheats/cheats.h"
#include "../options/options_screen.h"
#include "../options/screen_draw.h"
#include "../widescreen/hud_layout.h"

extern bool gh_tension_placable;

void install_overlays();
void install_rd9_sound();
const uint32_t* movie_frame(int& width, int& height);

// The OPTIONS screen (src/options) under the SDK's menu; Swap Sticks after the menu has had the pad.
static void ui(double fps, int frame_w, int frame_h, const char* backend) {
    screen_draw::draw();
    app::menu::Draw(fps, frame_w, frame_h, backend);
}

static void pad(int port, input::Pad& p) {
    app::menu::ApplyPad(port, p);
    options_screen::pad(p);
}

// 30 FPS shows two fields a frame; 60 FPS one.
static bool pair_fields() { return !gh_fps60_wanted(); }

static void init() {
    input::UseSinglePlayer();
    install_rd9_sound();
}

const app::GameInfo app::kGame = {
    .title = L"God Hand",
    .short_title = L"God Hand",
    .name = L"GodHand",
    .log = "godhand",
    .settings = "settings.toml",
    .splash = L"splash",
    .missing = L"Put the God Hand US disc image (.iso) in the assets folder.",
    .images = {{"SLUS_215.03", "GodHand"}},
    .options = {
        {"fps_counter", app::menu::FpsCounterFlag(), nullptr},
        {"swap_sticks", &gh_swap_sticks, nullptr},
        {"fps60", &gh_fps60_setting, nullptr},
        {"tension_placable", &gh_tension_placable, nullptr},
        {"menu_stretch", &gh_menu_stretch, nullptr},
        {"cheat_god_mode", &cheats::kList[0].on, nullptr},
        {"cheat_invincible", &cheats::kList[1].on, nullptr},
        {"cheat_one_hit_kills", &cheats::kList[2].on, nullptr},
        {"cheat_enemies_no_death", &cheats::kList[3].on, nullptr},
        {"cheat_instant_dizzy", &cheats::kList[4].on, nullptr},
        {"cheat_free_god_hand", &cheats::kList[5].on, nullptr},
        {"cheat_all_reels", &cheats::kList[6].on, nullptr},
        {"cheat_all_techniques", &cheats::kList[7].on, nullptr},
        {"cheat_max_gold", &cheats::kList[8].on, nullptr},
        {"cheat_max_health_tension", &cheats::kList[9].on, nullptr},
        {"cheat_max_combo", &cheats::kList[10].on, nullptr},
    },
    .load = app::keys::Load,
    .save = app::keys::Save,
    .init = init,
    .loaded = install_overlays,
    .window = options_screen::window,
    .message = app::menu::HandleMessage,
    .ui = ui,
    .pad = pad,
    .rumble = nullptr,
    .widescreen_2d = true,
    .pair_fields = pair_fields,
    .movie_frame = movie_frame,
    .picture_4_3 = hud::picture4_3,
};
