#pragma once

#include <string>
#include <vector>

// Single source of truth for FluentSwitcher.json keys and defaults shared between the engine and SettingsUi.
namespace ConfigKeys {

inline constexpr const char* kIsMonitorAdmin = "isMonitorAdmin";
inline constexpr const char* kForceDbgMode = "force_DbgMode";
inline constexpr const char* kDisableAccessibility = "disableAccessebility";
inline constexpr const char* kFlagsSet = "flagsSet";
inline constexpr const char* kTrayIcon = "tray_icon";
inline constexpr const char* kCaretFlagSet = "caret_flag_set";
inline constexpr const char* kDisableInPrograms = "disableInPrograms";
inline constexpr const char* kAutoswitchConsole = "autoswitch_console";
inline constexpr const char* kAutoswitchOff = "autoswitch_off";
inline constexpr const char* kAlternativeLayoutChange = "AlternativeLayoutChange";
inline constexpr const char* kConfigVersion = "config_version";
inline constexpr const char* kLayoutsInfo = "layouts_info";
inline constexpr const char* kLayoutsAway = "layouts_away";
inline constexpr const char* kFixRAlt = "fixRAlt";
inline constexpr const char* kFixRAltLay = "fixRAlt_lay_";
inline constexpr const char* kRunPrograms = "run_programs";
inline constexpr const char* kQuickPressMs = "quick_press_ms";
inline constexpr const char* kWinHotkeyCycleLang = "win_hotkey_cycle_lang";
inline constexpr const char* kUiTheme = "ui_theme";
inline constexpr const char* kRecordSides = "record_sides";
inline constexpr const char* kCheckUpdates = "check_updates";
inline constexpr const char* kUpdateRules = "update_rules";
inline constexpr const char* kUpdateBeta = "update_beta";
inline constexpr const char* kTrayClick = "tray_click";
inline constexpr const char* kTrayDoubleClick = "tray_double_click";
inline constexpr const char* kSoundSwitch = "sound_switch";
inline constexpr const char* kSoundFix = "sound_fix";
inline constexpr const char* kSoundBluetoothMs = "sound_bluetooth_ms";
inline constexpr const char* kTranslitTable = "translit_table";

inline constexpr const char* kTwoCaps = "two_caps";
inline constexpr const char* kFixLoneI = "fix_lone_i";
inline constexpr const char* kTwoCapsExceptions = "two_caps_exceptions";
inline constexpr const char* kTwoCapsUndo = "two_caps_undo";
inline constexpr const char* kAutoswitch = "autoswitch";
inline constexpr const char* kAutoswitchEarly = "autoswitch_early";
inline constexpr const char* kAutoswitchLearn = "autoswitch_learn";
inline constexpr const char* kAutoswitchExceptions = "autoswitch_exceptions";
inline constexpr const char* kAutoswitchUndo = "autoswitch_undo";
inline constexpr const char* kAutoswitchForce = "autoswitch_force";
inline constexpr const char* kAutoswitchFix = "autoswitch_fix";
inline constexpr const char* kLearned = "learned";
inline constexpr const char* kAutoswitchJournal = "autoswitch_journal";
inline constexpr const char* kGuiLang = "gui_lang";
inline constexpr const char* kUseBritishFlag = "useBritishFlag";
inline constexpr const char* kRetypeKeys = "retype_keys";
inline constexpr const char* kWorkInRemote = "work_in_remote";
inline constexpr const char* kWorkInRemoteManual = "work_in_remote_manual";
inline constexpr const char* kWorkInRemoteAutoswitch = "work_in_remote_autoswitch";
inline constexpr const char* kSettingsWindow = "settings_window";
inline constexpr const char* kUiWordlistSort = "ui_wordlist_sort";
inline constexpr const char* kEnabled = "enabled";
inline constexpr const char* kCapslockOff = "capslock_off";
inline constexpr const char* kRetypeDelayMs = "retype_delay_ms";
inline constexpr const char* kCaretFlag = "caret_flag";
inline constexpr const char* kCaretFlagSize = "caret_flag_size";
inline constexpr const char* kCaretFlagPlace = "caret_flag_place";
inline constexpr const char* kCaretFlagOpacity = "caret_flag_opacity";
inline constexpr const char* kCaretFlagBriefMs = "caret_flag_brief_ms";
inline constexpr const char* kCaretFlagPauseMs = "caret_flag_pause_ms";
inline constexpr const char* kBriefOnLayout = "brief_on_layout";
inline constexpr const char* kBriefOnWindow = "brief_on_window";
inline constexpr const char* kBriefOnField = "brief_on_field";
inline constexpr const char* kBriefOnClick = "brief_on_click";
inline constexpr const char* kFlagHidePrimary = "flag_hide_primary";
inline constexpr const char* kFlagPrimaryLayout = "flag_primary_layout";
inline constexpr const char* kMouseFlag = "mouse_flag";
inline constexpr const char* kMouseFlagSet = "mouse_flag_set";
inline constexpr const char* kMouseFlagOpacity = "mouse_flag_opacity";
inline constexpr const char* kFlagCapslock = "flag_capslock";
inline constexpr const char* kHotkeys = "hotkeys";

inline const std::vector<std::string>& DefaultAutoswitchForce() {
	static const std::vector<std::string> kDefault = { "the", "a" };
	return kDefault;
}

}
