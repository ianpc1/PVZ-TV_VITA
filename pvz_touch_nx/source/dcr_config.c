/* dcr_config.c -- <game folder>/config.ini, the player's settings: PvZ's
 * options, on the runtime's INI engine (runtime/source/rt_cfg.c).
 *
 * Written with every option, its default and a line of explanation on the
 * first start; an existing file is appended to (options a newer build adds,
 * at the end, with their defaults), so edits and comments survive updates.
 * Plain INI: [section], key = value, # comments; booleans take true/false,
 * yes/no, on/off, 1/0. Read once at start-up: changes apply the next time the
 * game starts.
 *
 * [game] is the mod's own settings screen (Homura; the APK's
 * assets/defaultSetting.xml gives the defaults used here), [cheats] its cheat
 * menu (Preferences.Changes feature ids, see Main.cpp of the mod): a row's
 * tag says which (TAG_HS + an HS_ index, or a cheat's feature id). MIT.
 */
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "dcr_config.h"
#include "rt_cfg.h"
#include "util.h"

static DcrConfig g_cfg = {
    .english = 1,
    .homura = {[HS_XBOX_PAUSE] = 1, [HS_NORMAL_LEVEL] = 1, [HS_CLASSIC_SHOVEL] = 1,
               [HS_IMITATER_GREY] = 1, [HS_SHOW_HOUSE] = 1, [HS_NEW_COB_CANNON] = 1,
               [HS_AUTO_FIX_POS] = 1, [HS_PIN_SEED_BANK] = 1, [HS_DYNAMIC_PREVIEW] = 1,
               [HS_PLAY_VIDEO] = 1},
    .second_touch = 1,
    .rumble = 1,
    .res_w = 1280,
    .res_h = 720,
    .boost = 1,
    .load_mod = 1,
};

const DcrConfig *dcr_config(void) { return &g_cfg; }

/* A row's tag: a cheat's Preferences.Changes feature id (1..), or TAG_HS + an
 * HS_ setting of the mod's settings screen. */
#define TAG_HS 1000
#define H(i) &g_cfg.homura[i], 0, 0, 0, TAG_HS + (i)
#define C(id) NULL, 0, 0, 0, (id)
#define N NULL, 0, 0, 0, 0

static const CfgOpt k_opts[] = {
    {"game", "language", "english",
     "Values: english, chinese -- Game text language.",
     CFG_CHOICE, "english,chinese", N},
    /* ---- the mod's settings screen ---- */
    {"game", "xbox_pause_menu", "true",
     "Values: true, false -- Xbox-style pause menu with extra options.",
     CFG_BOOL, NULL, H(HS_XBOX_PAUSE)},
    {"game", "classic_shovel", "true",
     "Values: true, false -- Shovel can dig up a Pumpkin on its own.",
     CFG_BOOL, NULL, H(HS_CLASSIC_SHOVEL)},
    {"game", "original_adventure_difficulty", "true",
     "Values: true, false -- true: standard PvZ difficulty; false: uses adventure_difficulty below.",
     CFG_BOOL, NULL, H(HS_NORMAL_LEVEL)},
    {"game", "adventure_difficulty", "tv_touch",
     "Values: tv_touch, transmension, toumai, custom (used when original_adventure_difficulty = false)\n"
     "#   tv_touch     : extremely difficult (mod default)\n"
     "#   transmension : TV edition difficulty\n"
     "#   toumai       : very difficult (20 levels from 3-10)\n"
     "#   custom       : reads data/files/properties/levels.xml",
     CFG_CHOICE, "tv_touch,transmension,toumai,custom", N},
    {"game", "grey_imitater_plants", "true",
     "Values: true, false -- Draw Imitater copies in grey.",
     CFG_BOOL, NULL, H(HS_IMITATER_GREY)},
    {"game", "show_house_on_main_menu", "true",
     "Values: true, false -- Show the House / Leaderboards button on the main menu.",
     CFG_BOOL, NULL, H(HS_SHOW_HOUSE)},
    {"game", "mobile_cob_cannon_target", "true",
     "Values: true, false -- Mobile-style Cob Cannon crosshair.",
     CFG_BOOL, NULL, H(HS_NEW_COB_CANNON)},
    {"game", "auto_center_cursor", "false",
     "Values: true, false -- Snap cursor to tile center (for touch; false feels better on stick).",
     CFG_BOOL, NULL, H(HS_AUTO_FIX_POS)},
    {"game", "seed_bank_on_top", "true",
     "Values: true, false -- Keep the seed bank drawn above everything.",
     CFG_BOOL, NULL, H(HS_PIN_SEED_BANK)},
    {"game", "dynamic_planting_preview", "true",
     "Values: true, false -- Animated plant preview on the hovered tile.",
     CFG_BOOL, NULL, H(HS_DYNAMIC_PREVIEW)},
    {"game", "show_seed_cooldown", "false",
     "Values: true, false -- Show exact recharge timer on seed packets.",
     CFG_BOOL, NULL, H(HS_SHOW_COOLDOWN)},
    {"game", "manual_collect", "false",
     "Values: true, false -- Disable auto-collection of sun and coins.",
     CFG_BOOL, NULL, H(HS_MANUAL_COLLECT)},
    {"game", "disable_item_bar", "true",
     "Values: true, false -- Hide the TV special item bar.",
     CFG_BOOL, NULL, H(HS_DISABLE_SHOP)},
    {"game", "hide_grass_and_poles", "false",
     "Values: true, false -- Hide foreground grass and power poles.",
     CFG_BOOL, NULL, H(HS_HIDE_COVER)},
    {"game", "no_trash_can_zombies", "false",
     "Values: true, false -- Remove Trash Can Zombies from Survival waves.",
     CFG_BOOL, NULL, H(HS_NO_TRASH_BIN)},
    {"game", "xbox_music", "false",
     "Values: true, false -- Use Xbox BGM instead of TV BGM.",
     CFG_BOOL, NULL, H(HS_XBOX_MUSIC)},
    {"game", "skip_logo", "false",
     "Values: true, false -- Skip the PopCap logo animation at start-up.",
     CFG_BOOL, NULL, H(HS_SKIP_LOGO)},
    {"game", "button_pictures", "true",
     "Values: true, false -- Draw button icons in text (false: spell button names).",
     CFG_BOOL, NULL, N},
    {"game", "touch_logo", "true",
     "Values: true, false -- Use the custom Plants vs. Zombies Touch logo.",
     CFG_BOOL, NULL, N},
    {"game", "intro_video", "false",
     "Values: true, false -- Intro video (disabled on PS Vita).",
     CFG_BOOL, NULL, H(HS_PLAY_VIDEO)},
    {"game", "advanced_pause", "false",
     "Values: true, false -- Allow planting, digging and firing Cob Cannons while paused.",
     CFG_BOOL, NULL, N},
    /* ---- the mod's cheat menu ---- */
    {"cheats", "unlimited_sun", "false",
     "Values: true, false -- Infinite sun.",
     CFG_BOOL, NULL, C(1)},
    {"cheats", "place_anywhere", "false",
     "Values: true, false -- Plant anywhere (water, roof, on top of other plants).",
     CFG_BOOL, NULL, C(42)},
    {"cheats", "seeds_no_recharge", "false",
     "Values: true, false -- No seed packet cooldown.",
     CFG_BOOL, NULL, C(2)},
    {"cheats", "plants_reload_instantly", "false",
     "Values: true, false -- Plants attack/recharge instantly.",
     CFG_BOOL, NULL, C(3)},
    {"cheats", "mushrooms_awake", "false",
     "Values: true, false -- Mushrooms stay awake during daytime.",
     CFG_BOOL, NULL, C(4)},
    {"cheats", "game_speed", "off",
     "Values: off, 1.2, 1.5, 2, 2.5, 3, 5, 10 -- Game speed multiplier.",
     CFG_CHOICE, "off,1.2,1.5,2,2.5,3,5,10", C(8)},
    {"cheats", "show_plant_health", "false",
     "Values: true, false -- Show live HP numbers on plants.",
     CFG_BOOL, NULL, C(21)},
    {"cheats", "show_zombie_health", "false",
     "Values: true, false -- Show live HP numbers on zombies.",
     CFG_BOOL, NULL, C(23)},
    {"cheats", "show_armor_health", "false",
     "Values: true, false -- Show live HP numbers on zombie helmets and shields.",
     CFG_BOOL, NULL, C(24)},
    {"cheats", "clear_fog", "false",
     "Values: true, false -- Remove fog in Fog levels.",
     CFG_BOOL, NULL, C(6)},
    {"cheats", "transparent_vases", "false",
     "Values: true, false -- See inside Vasebreaker vases.",
     CFG_BOOL, NULL, C(43)},
    {"cheats", "zombies_cannot_enter_house", "false",
     "Values: true, false -- Zombies cannot enter the house (no Game Over).",
     CFG_BOOL, NULL, C(45)},
    {"cheats", "no_lawn_mowers", "false",
     "Values: true, false -- Remove lawn mowers.",
     CFG_BOOL, NULL, C(88)},
    /* ---- PS Vita controls & display ---- */
    {"controls", "swap_a_b", "false",
     "Values: true, false -- Swap confirm and back buttons (Cross / Circle).",
     CFG_BOOL, NULL, N},
    {"controls", "scheme", "xbox",
     "Values: xbox, tv -- xbox: console gamepad mode (recommended); tv: Android TV remote mode.",
     CFG_CHOICE, "xbox,tv", N},
    {"touch", "second_finger_on_lawn", "true",
     "Values: true, false -- Allow two-finger touch on the lawn.",
     CFG_BOOL, NULL, N},
    {"display", "fps_mode", "unlocked",
     "Values: unlocked, 60, 30 -- unlocked: VSync off (max FPS); 60: 60 Hz VSync; 30: locked 30 FPS at normal speed.",
     CFG_CHOICE, "unlocked,60,30", N},
    {"debug", "debug_log", "0",
     "Values: 0, 1, 2, 3 -- 0: off (no log files); 1: basic (5s FPS + RAM usage + load time); 2: fps (deep FPS & hitch profiler >= 33 ms); 3: full (all logs: loading, I/O, texcache, FPS, OOM).",
     CFG_CHOICE, "0,1,2,3,false,true", N},
    {"debug", "log_java_calls", "false",
     "Values: true, false -- Log every JNI call to debug log (slow; for bug reports).",
     CFG_BOOL, NULL, N},
    {"debug", "load_touch_mod", "true",
     "Values: true, false -- false: run vanilla PvZ TV without libHomura.so.",
     CFG_BOOL, NULL, N},
    {"debug", "mod_from_apk", "false",
     "Values: true, false -- Load libHomura.so straight from the APK.",
     CFG_BOOL, NULL, N},
    /* [config] version = 2: the engine's row, last (CfgTable.version) */
};

static const CfgSection k_sections[] = {
    {"cheats", "# The mod's cheat menu. They change the game as it plays; saves made with\n"
               "# them on keep what they got.\n"},
};

/* Defaults that changed. Version 1 files came with profile_startup_seconds =
 * 90 (a test build's default): turned off once, the rest of the file kept. */
static const CfgMigrate k_migrate[] = {
    {"debug", "profile_startup_seconds", "90", "0", 0},
};

static void apply(void) {
  g_cfg.ncheats = 0;
  for (unsigned i = 0; i < CFG_COUNT(k_opts); i++) {
    const CfgOpt *o = &k_opts[i];
    if (o->tag <= 0 || o->tag >= TAG_HS)
      continue; /* the HS_ rows went to their dst */
    int v = rt_config_int(o->section, o->key); /* a bool 1/0, a choice its index */
    if (v && g_cfg.ncheats < (int)(sizeof g_cfg.cheats / sizeof g_cfg.cheats[0]))
      g_cfg.cheats[g_cfg.ncheats++] = (CheatSetting){o->tag, v, o->kind == CFG_CHOICE};
  }
  g_cfg.english = rt_config_int("game", "language") == 0;
  g_cfg.touch_logo = rt_config_bool("game", "touch_logo");
  g_cfg.button_pictures = rt_config_bool("game", "button_pictures");
  g_cfg.special_pause = rt_config_bool("game", "advanced_pause");
  g_cfg.adventure_levels = rt_config_int("game", "adventure_difficulty");
  g_cfg.swap_ab = rt_config_bool("controls", "swap_a_b");
  g_cfg.rumble = 0;
  g_cfg.pointer = 0;
  g_cfg.mod_from_apk = rt_config_bool("debug", "mod_from_apk");
  g_cfg.xbox_scheme = rt_config_int("controls", "scheme") == 0;
  g_cfg.second_touch = rt_config_bool("touch", "second_finger_on_lawn");
  g_cfg.load_mod = rt_config_bool("debug", "load_touch_mod");
  {
    int dl = rt_config_int("debug", "debug_log");
    g_cfg.debug_log = (dl == 4) ? DCR_LOG_OFF : (dl == 5) ? DCR_LOG_FULL : dl;
  }
  g_cfg.fps_mode = rt_config_int("display", "fps_mode");
  const RtConfig *rt = rt_config();
  g_cfg.boost = 0;
  g_cfg.gl_selftest = 0;
  g_cfg.boot_log = 0;
  g_cfg.log_jni = rt->log_jni;
  g_cfg.res_w = rt->res_w;
  g_cfg.res_h = rt->res_h;

  char on[512];
  int n = 0;
  for (unsigned i = 0; i < CFG_COUNT(k_opts) && n < (int)sizeof on - 48; i++)
    if (k_opts[i].tag >= TAG_HS && g_cfg.homura[k_opts[i].tag - TAG_HS])
      n += snprintf(on + n, sizeof on - n, " %s", k_opts[i].key);
  debugPrintf("[config] game settings on:%s\n", n ? on : " (none)");
  n = 0;
  on[0] = 0;
  for (int i = 0; i < g_cfg.ncheats && n < (int)sizeof on - 32; i++)
    n += snprintf(on + n, sizeof on - n, " %d=%d", g_cfg.cheats[i].id, g_cfg.cheats[i].value);
  debugPrintf("[config] %s; cheats:%s; fps_mode=%s, A/B %s, second finger %s\n",
              g_cfg.english ? "English" : "Chinese", g_cfg.ncheats ? on : " none",
              rt_config_get("display", "fps_mode"),
              g_cfg.swap_ab ? "swapped" : "normal", g_cfg.second_touch ? "on" : "off");
}

static const CfgTable k_table = {
    .opts = k_opts,
    .nopts = CFG_COUNT(k_opts),
    .sections = k_sections,
    .nsections = CFG_COUNT(k_sections),
    .migrate = k_migrate,
    .nmigrate = CFG_COUNT(k_migrate),
    .version = 2,
    .apply = apply,
};

void dcr_config_load(void) { rt_config_load(&k_table); }
