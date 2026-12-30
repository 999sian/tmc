#include "port_i18n.h"
#include "port_runtime_config.h"

#ifndef TMC_N64
#include <SDL3/SDL.h>
#endif
#include <cstring>

static const char* const sLangEn[PORT_STR_COUNT] = {
    /* Tabs */
    "Items###tab_items",
    "Display###tab_display",
    "Saves###tab_saves",
    "Profiles###tab_profiles",
    "Equip###tab_equip",
    "Controls###tab_controls",
    "Warp###tab_warp",
    "Entities###tab_entities",
    "Flags###tab_flags",
    "Memory###tab_memory",
    "Randomizer###tab_rando",
    "Audio###tab_audio",
    "Accessibility###tab_a11y",
    "Reborn###tab_reborn",
    "Practice###tab_practice",
    "Map Editor###tab_map_editor",
    "Achievements###tab_achievements",

    /* Global chrome & footer */
    "Close X###btn_close",
    "Skip launcher on future runs###chk_skip_launcher",
    "Pause game while this menu is open###chk_pause_menu",
    "Confirm before quitting###chk_confirm_quit",
    "Quit to Desktop###btn_quit_desktop",
    "Ribbon mode (uncheck for classic menu)###chk_ribbon",
    "(F8 or Select+Start also toggles)",
    "F5/F6 quicksave/load   F9 bug report   -   see the Controls tab for all hotkeys",

    /* Display tab */
    "Overlay language",
    "Window scale",
    "Filter",
    "Target FPS",
    "uncapped",
    "Decouple game speed",
    "Show FPS counter",
    "3D view (experimental)",
    "Internal scale",
    "Aspect ratio",
    "Renderer",
    "(restart)",
    "GPU rasterizer",
    "(CPU fallback)",
    "(needs GPU backend)",
    "Background",
    "CRT filter",
    "Shader preset",
    "Off###preset_off",
    "Rescan###preset_rescan",
    "Widescreen (WIP)###chk_ws",
    "Fullscreen###chk_fs",
    "Hide cursor in fullscreen###chk_hide_cur",
    "VSync###chk_vsync",
    "Discord RPC###chk_discord",
    "GBA colour correction###chk_color_correct",
    "LCD persistence###chk_lcd_persist",
    "Persistence strength###sld_persist",
    "HD dialogue (original glyphs)###chk_hd_dlg",
    "Widescreen menu artwork###chk_menu_art",
    "Hold to advance text###chk_hold_adv",

    /* Audio tab */
    "Master volume###sld_master_vol",
    "Music volume###sld_music_vol",
    "Mute music###chk_mute_music",
    "SFX volume###sld_sfx_vol",
    "Mute SFX###chk_mute_sfx",
    "GBA-accurate audio###chk_gba_audio",
    "Stereo width",
    "Reverb",
    "Per-category SFX mutes. Each toggle suppresses the matching sound IDs at the SoundReq / EnqueueSFX entry points - music and other SFX are untouched.",

    /* Saves tab */
    "Save & Quit to Title###btn_save_quit_title",
    "Quit to Title (no save)###btn_quit_title",
    "Console-Parity mode (legit-run integrity)###chk_console_parity",
    "Save-states disabled while Console-Parity is ON.",
    "Auto-save###chk_autosave",
    "Interval (s)###sld_autosave_int",
    "Auto-save on area change###chk_autosave_area",
    "Slot",
    "Actions",
    "Timestamp",
    "Quick",
    "Save###btn_save",
    "Load###btn_load",
    "(empty)",

    /* Profiles tab */
    "Active profile: %s",
    "Profile File",
    "Status",
    "active",
    "Activate###btn_activate",
    "Rename###btn_rename",
    "Delete###btn_delete",
    "Confirm delete###btn_confirm_del",
    "Cancel###btn_cancel",
    "+ Save current as new profile###btn_new_profile",

    /* Accessibility tab */
    "Backend",
    "Enable TTS",
    "Rate",
    "Pitch",
    "Volume",
    "Voice",
    "Language",
    "Test voice###btn_tts_test",
    "Stop###btn_tts_stop",
    "Read focus###btn_tts_focus",
    "Scan surroundings (F10)###btn_a11y_scan",
    "Cycle (Shift+F10)###btn_a11y_cycle",
    "Look around (Ctrl+F10)###btn_a11y_look",
    "Passive cues###chk_a11y_passive",
    "Footsteps###chk_a11y_foot",
    "Hazards###chk_a11y_hazards",
    "Enemy radar###chk_a11y_radar",
    "Walls###chk_a11y_walls",

    /* Phase 2: Entities tab */
    "Live entities: %d",
    "(snapshot, refreshed each frame)",
    "List",
    "Kind",

    /* Phase 2: Equip tab */
    "Assigned Item",
    "Cycle",

    /* Phase 2: Map Editor tab */
    "Direct Level Editor Mode",
    "Enable Direct Painting Overlay###chk_map_editor",
    "Unavailable on the SDL_GPU renderer backend.",
    "Controls & Hotkeys:",

    /* Phase 2: Memory tab */
    "Watch arbitrary GBA memory live: EWRAM 0x02xxxxxx, IWRAM 0x03xxxxxx, I/O 0x04xxxxxx, palette 0x05xxxxxx, VRAM 0x06xxxxxx, OAM 0x07xxxxxx, ROM 0x08xxxxxx.",
    "Session-only: watches are not saved to config.",
    "Add watch###btn_add_watch",
    "<unmapped>",
    "Watches: %d / 32",
    "Clear all###btn_clear_watches",
    "Address",
    "Width",
    "Value",

    /* Phase 2: Practice tab */
    "Speedrun practice tools. Overlays draw over the game whenever their toggle is on (independent of this menu).",
    "Overlays",
    "Show IGT timer###chk_igt",
    "Show input display###chk_inputs",
    "Show input history###chk_history",
    "Timer",
    "Start###btn_timer_toggle",
    "Reset timer###btn_timer_reset",
    "Split###btn_split",
    "Clear splits###btn_clear_splits",
    "Time",
    "Delta",
    "Practice point",
    "Set point###btn_set_pt",
    "Reload point###btn_reload_pt",
    "(set)",
    "Speed",
    "Slow-mo###sld_slowmo",
    "Resume###btn_pause_toggle",
    "Pause###btn_pause_toggle",
    "Hotkeys",

    /* Phase 2: Reborn tab */
    "Quality-of-life features ported from Minish Cap Reborn (GPL-3.0); see THIRD-PARTY-LICENSES.md. Toggles persist until tmc_pc closes.",
    "Analog deadzone###sld_analog_dz",

    /* Phase 2: Controls / Flags / Items / Warp headers */
    "Keyboard shortcuts###hdr_shortcuts",
    "Key",
    "Action",
    "Roll attack macro###chk_roll_macro",
    "Flag notifications (log + on-screen toast on flag set)###chk_flag_notif",
    "Bank",
    "Jump to current area###btn_flag_jump",
    "Search",
    "Clear###btn_clear",
    "Show only active###chk_only_active",
    "Dungeon",
    "Jump to current###btn_dng_jump",
    "Map###chk_dng_map",
    "Compass###chk_dng_comp",
    "Big Key###chk_dng_big",
    "Small keys###inp_dng_keys",
    "Teleport (current room):",
    "Use Link's pos###btn_link_pos",
    "(in-game only)",
    "Noclip (walk through walls)###chk_noclip",
    "No damage###chk_no_dmg",
    "Grow to Normal Size###btn_minish",
    "Shrink to Minish###btn_minish",
    "All###warpLet",
};

/* ASCII-safe French so all characters render cleanly on ImGui's default font
 * without requiring a custom bundled Latin-1 TTF. */
static const char* const sLangFr[PORT_STR_COUNT] = {
    /* Tabs */
    "Objets###tab_items",
    "Affichage###tab_display",
    "Sauvegardes###tab_saves",
    "Profils###tab_profiles",
    "Equipement###tab_equip",
    "Controles###tab_controls",
    "Warp###tab_warp",
    "Entites###tab_entities",
    "Drapeaux###tab_flags",
    "Memoire###tab_memory",
    "Randomizer###tab_rando",
    "Audio###tab_audio",
    "Accessibilite###tab_a11y",
    "Reborn###tab_reborn",
    "Entrainement###tab_practice",
    "Editeur de carte###tab_map_editor",
    "Succes###tab_achievements",

    /* Global chrome & footer */
    "Fermer X###btn_close",
    "Ignorer le lanceur aux prochains demarrages###chk_skip_launcher",
    "Mettre le jeu en pause quand ce menu est ouvert###chk_pause_menu",
    "Confirmer avant de quitter###chk_confirm_quit",
    "Quitter vers le bureau###btn_quit_desktop",
    "Mode ruban (decocher pour le menu classique)###chk_ribbon",
    "(F8 ou Select+Start pour afficher/masquer)",
    "F5/F6 sauvegarde/charge rapide   F9 rapport de bug   -   voir Controles pour tous les raccourcis",

    /* Display tab */
    "Langue de l'overlay",
    "Echelle fenetre",
    "Filtre",
    "FPS cible",
    "illimite",
    "Decoupler vitesse du jeu",
    "Afficher compteur FPS",
    "Vue 3D (experimental)",
    "Echelle interne",
    "Format d'image",
    "Moteur de rendu",
    "(redemarrage)",
    "Rasteriseur GPU",
    "(fallback CPU)",
    "(backend GPU requis)",
    "Arriere-plan",
    "Filtre CRT",
    "Preset shader",
    "Desactive###preset_off",
    "Rescanner###preset_rescan",
    "Ecran large (WIP)###chk_ws",
    "Plein ecran###chk_fs",
    "Masquer curseur plein ecran###chk_hide_cur",
    "VSync###chk_vsync",
    "Discord RPC###chk_discord",
    "Correction couleurs GBA###chk_color_correct",
    "Persistance LCD###chk_lcd_persist",
    "Force persistance###sld_persist",
    "Dialogues HD (glyphes origine)###chk_hd_dlg",
    "Decor menus ecran large###chk_menu_art",
    "Maintenir pour avancer texte###chk_hold_adv",

    /* Audio tab */
    "Volume principal###sld_master_vol",
    "Volume musique###sld_music_vol",
    "Couper musique###chk_mute_music",
    "Volume effets (SFX)###sld_sfx_vol",
    "Couper SFX###chk_mute_sfx",
    "Audio fidele GBA###chk_gba_audio",
    "Largeur stereo",
    "Reverberation",
    "Coupures SFX par categorie. Chaque option desactive les sons correspondants aux points d'entree SoundReq / EnqueueSFX - la musique et les autres effets ne sont pas touches.",

    /* Saves tab */
    "Sauvegarder et quitter au titre###btn_save_quit_title",
    "Quitter au titre (sans sauver)###btn_quit_title",
    "Mode Console-Parity (integrite run)###chk_console_parity",
    "Save-states desactives tant que Console-Parity est actif.",
    "Sauvegarde auto###chk_autosave",
    "Intervalle (s)###sld_autosave_int",
    "Sauvegarde auto au changement de zone###chk_autosave_area",
    "Empl.",
    "Actions",
    "Horodatage",
    "Rapide",
    "Sauver###btn_save",
    "Charger###btn_load",
    "(vide)",

    /* Profiles tab */
    "Profil actif : %s",
    "Fichier profil",
    "Statut",
    "actif",
    "Activer###btn_activate",
    "Renommer###btn_rename",
    "Supprimer###btn_delete",
    "Confirmer suppression###btn_confirm_del",
    "Annuler###btn_cancel",
    "+ Enregistrer comme nouveau profil###btn_new_profile",

    /* Accessibility tab */
    "Backend",
    "Activer TTS",
    "Vitesse",
    "Tonalite",
    "Volume",
    "Voix",
    "Langue",
    "Tester la voix###btn_tts_test",
    "Stop###btn_tts_stop",
    "Lire le focus###btn_tts_focus",
    "Scanner environs (F10)###btn_a11y_scan",
    "Suivant (Shift+F10)###btn_a11y_cycle",
    "Regarder autour (Ctrl+F10)###btn_a11y_look",
    "Indices passifs###chk_a11y_passive",
    "Bruits de pas###chk_a11y_foot",
    "Dangers###chk_a11y_hazards",
    "Radar ennemis###chk_a11y_radar",
    "Murs###chk_a11y_walls",

    /* Phase 2: Entities tab */
    "Entites actives : %d",
    "(instantane, rafraichi chaque image)",
    "Liste",
    "Type",

    /* Phase 2: Equip tab */
    "Objet assigne",
    "Changer",

    /* Phase 2: Map Editor tab */
    "Mode editeur de niveau direct",
    "Activer la superposition de dessin###chk_map_editor",
    "Indisponible avec le backend de rendu SDL_GPU.",
    "Controles et raccourcis :",

    /* Phase 2: Memory tab */
    "Surveiller la memoire GBA en direct : EWRAM 0x02xxxxxx, IWRAM 0x03xxxxxx, I/O 0x04xxxxxx, palette 0x05xxxxxx, VRAM 0x06xxxxxx, OAM 0x07xxxxxx, ROM 0x08xxxxxx.",
    "Session uniquement : non sauvegarde dans la config.",
    "Ajouter###btn_add_watch",
    "<non mappe>",
    "Surveillances : %d / 32",
    "Tout effacer###btn_clear_watches",
    "Adresse",
    "Taille",
    "Valeur",

    /* Phase 2: Practice tab */
    "Outils d'entrainement speedrun. Les overlays s'affichent en jeu des que leur option est active (independamment de ce menu).",
    "Overlays",
    "Afficher chronometre IGT###chk_igt",
    "Afficher entrees manette###chk_inputs",
    "Afficher historique entrees###chk_history",
    "Chronometre",
    "Demarrer###btn_timer_toggle",
    "Reinitialiser###btn_timer_reset",
    "Split###btn_split",
    "Effacer splits###btn_clear_splits",
    "Temps",
    "Ecart",
    "Point d'entrainement",
    "Definir point###btn_set_pt",
    "Recharger point###btn_reload_pt",
    "(defini)",
    "Vitesse",
    "Ralenti###sld_slowmo",
    "Reprendre###btn_pause_toggle",
    "Pause###btn_pause_toggle",
    "Raccourcis",

    /* Phase 2: Reborn tab */
    "Ameliorations de confort portees depuis Minish Cap Reborn (GPL-3.0) ; voir THIRD-PARTY-LICENSES.md. Les options restent actives jusqu'a la fermeture.",
    "Zone morte analogique###sld_analog_dz",

    /* Phase 2: Controls / Flags / Items / Warp headers */
    "Raccourcis clavier###hdr_shortcuts",
    "Touche",
    "Action",
    "Macro roulade attaque###chk_roll_macro",
    "Notifications de drapeaux (log + toast a l'activation)###chk_flag_notif",
    "Banque",
    "Zone actuelle###btn_flag_jump",
    "Rechercher",
    "Effacer###btn_clear",
    "Actifs uniquement###chk_only_active",
    "Donjon",
    "Donjon actuel###btn_dng_jump",
    "Carte###chk_dng_map",
    "Boussole###chk_dng_comp",
    "Grande cle###chk_dng_big",
    "Petites cles###inp_dng_keys",
    "Teleporter (salle actuelle) :",
    "Pos. de Link###btn_link_pos",
    "(en jeu uniquement)",
    "Noclip (traverser murs)###chk_noclip",
    "Invincible###chk_no_dmg",
    "Taille normale###btn_minish",
    "Retrecir (Minish)###btn_minish",
    "Tout###warpLet",
};

static bool sLocaleCached = false;
static PortUiLang sCachedLocaleLang = PORT_UI_LANG_EN;

extern "C" void Port_I18n_InvalidateLocaleCache(void) {
    sLocaleCached = false;
}

static PortUiLang DetectAutoLanguage(void) {
    /* First respect explicit in-game language preference (2 = French on TMC). */
    const int pref = Port_Config_PreferredLanguage();
    if (pref == 2)
        return PORT_UI_LANG_FR;
    if (pref == 1)
        return PORT_UI_LANG_EN;

    if (sLocaleCached)
        return sCachedLocaleLang;

#ifndef TMC_N64
    int count = 0;
    SDL_Locale** locales = SDL_GetPreferredLocales(&count);
    if (locales != nullptr) {
        PortUiLang detected = PORT_UI_LANG_EN;
        for (int i = 0; i < count; ++i) {
            if (locales[i] && locales[i]->language) {
                if (std::strncmp(locales[i]->language, "fr", 2) == 0) {
                    detected = PORT_UI_LANG_FR;
                    break;
                }
                if (std::strncmp(locales[i]->language, "en", 2) == 0) {
                    detected = PORT_UI_LANG_EN;
                    break;
                }
            }
        }
        SDL_free(locales);
        sCachedLocaleLang = detected;
        sLocaleCached = true;
        return sCachedLocaleLang;
    }
#endif
    sCachedLocaleLang = PORT_UI_LANG_EN;
    sLocaleCached = true;
    return sCachedLocaleLang;
}

extern "C" PortUiLang Port_I18n_GetLanguage(void) {
    int v = Port_Config_UiLanguage();
    if (v < 0 || v >= PORT_UI_LANG_COUNT)
        return PORT_UI_LANG_AUTO;
    return (PortUiLang)v;
}

extern "C" PortUiLang Port_I18n_GetEffectiveLanguage(void) {
    PortUiLang lang = Port_I18n_GetLanguage();
    if (lang == PORT_UI_LANG_AUTO)
        return DetectAutoLanguage();
    return lang;
}

extern "C" void Port_I18n_SetLanguage(PortUiLang lang) {
    int v = (int)lang;
    if (v < 0 || v >= PORT_UI_LANG_COUNT)
        v = 0;
    Port_Config_SetUiLanguage(v);
}

extern "C" void Port_I18n_CycleLanguage(int direction) {
    int cur = (int)Port_I18n_GetLanguage();
    int next = (cur + direction) % (int)PORT_UI_LANG_COUNT;
    if (next < 0)
        next += (int)PORT_UI_LANG_COUNT;
    Port_I18n_SetLanguage((PortUiLang)next);
}

extern "C" const char* Port_I18n_LanguageName(PortUiLang lang) {
    switch (lang) {
        case PORT_UI_LANG_AUTO:
            return "Auto";
        case PORT_UI_LANG_EN:
            return "English";
        case PORT_UI_LANG_FR:
            return "Francais";
        default:
            return "Auto";
    }
}

extern "C" const char* Port_I18n_Get(PortStrId id) {
    if (id < 0 || id >= PORT_STR_COUNT)
        return "";
    PortUiLang lang = Port_I18n_GetEffectiveLanguage();
    if (lang == PORT_UI_LANG_FR && sLangFr[id] != nullptr)
        return sLangFr[id];
    return sLangEn[id];
}
