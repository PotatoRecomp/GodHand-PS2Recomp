#include "app/app.h"
#include "app/keys.h"
#include "app/menu.h"
#include "core/input.h"
#include "core/diag.h"

void install_overlays();
void install_rd9_sound();
const uint32_t* movie_frame(int& width, int& height);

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
    },
    .load = app::keys::Load,
    .save = app::keys::Save,
    .init = init,
    .loaded = install_overlays,
    .window = nullptr,
    .message = app::menu::HandleMessage,
    .ui = app::menu::Draw,
    .pad = app::menu::ApplyPad,
    .rumble = nullptr,
    .pair_display_fields = !diag::EnvFlag("PS2_GODHAND_60FPS"),
    .movie_frame = movie_frame,
};
