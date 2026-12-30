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
};

static PortUiLang DetectAutoLanguage(void) {
    /* First respect explicit in-game language preference (2 = French on TMC). */
    const int pref = Port_Config_PreferredLanguage();
    if (pref == 2)
        return PORT_UI_LANG_FR;
    if (pref == 1)
        return PORT_UI_LANG_EN;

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
        return detected;
    }
#endif
    return PORT_UI_LANG_EN;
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
