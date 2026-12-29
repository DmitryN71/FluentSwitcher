#include "Settings.h"
#include "ConfigLock.h"
#include "json.hpp"

using json = nlohmann::json;

namespace nlohmann {

	void to_json(json& j, const HKL& p) {
		char sBuf[30] = { 0 };
		sprintf(sBuf, "0x%I64X", (uint64_t)p);
		j = sBuf;
	}

	void from_json(const json& j, HKL& p) {
		if (j.is_string()) {
			StrUtils::ToInt(j.get_ref<const std::string&>(), p);
		}
	}

	template <>
	struct adl_serializer<std::wstring> {
		static void to_json(json& j, const std::wstring& str) {
			j = StrUtils::Convert(str);
		}

		static void from_json(const json& j, std::wstring& str) {
			str = StrUtils::Convert(j.get_ref<const std::string&>());
		}
	};


	void to_json(json& j, const CHotKey& p) {
		j = p.ToString();
	}


	void from_json(const json& j, CHotKey& p) {
		if (j.is_string()) {
			p = CHotKey::FromString(j.get_ref<const std::string&>());
		}
	}
	void to_json(json& j, const CHotKeyList& p) {
		j = p.ToString();
	}

	void from_json(const json& j, CHotKeyList& p) {
		if (j.is_array()) { // old format
			p.keys = j;
			if (p.keys.empty()) {
				p.keys.resize(1);
			}
		}
		else if (j.is_string()) {
			p.FromString(j.get_ref<const std::string&>());
		}
	}


	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
		LayoutInfo,
		layout,
		enabled,
		win_hotkey,
		hotkey,
		badge
	)

		void to_json(json& j, const LayoutInfoList& p) {
		j = p.info;
	}

	void from_json(const json& j, LayoutInfoList& p) {
		j.get_to(p.info);
	}




	NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
		RunProgramInfo,
		cmd,
		args,
		elevated,
		hotkey,
		delay,
		enabled,
		type
	)


	// ProgramConfig - как NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT, но двумя списками: макрос берёт тип и не больше
	// 63 полей, с полями указателя мыши (1.5.14) список дошёл до предела (ревью 18.10.2026). Новое поле - в любой из
	// двух списков (до 63 в каждом); в файле порядок тот же - по алфавиту.
#define FS_PROGRAM_CONFIG_FIELDS_1 \
		isMonitorAdmin, \
		force_DbgMode, \
		disableAccessebility, \
		flagsSet, \
		tray_icon, \
		caret_flag_set, \
		disableInPrograms, \
		autoswitch_console, \
		autoswitch_off, \
		AlternativeLayoutChange, \
		config_version, \
		layouts_info, \
		layouts_away, \
		fixRAlt, \
		fixRAlt_lay_, \
		run_programs, \
		quick_press_ms, \
		win_hotkey_cycle_lang, \
		ui_theme, \
		record_sides, \
		check_updates, \
		update_rules, \
		update_beta, \
		tray_click, \
		tray_double_click, \
		sound_switch, \
		sound_fix, \
		sound_bluetooth_ms, \
		translit_table
#define FS_PROGRAM_CONFIG_FIELDS_2 \
		two_caps, \
		fix_lone_i, \
		two_caps_exceptions, \
		two_caps_undo, \
		autoswitch, \
		autoswitch_early, \
		autoswitch_learn, \
		autoswitch_exceptions, \
		autoswitch_undo, \
		autoswitch_force, \
		autoswitch_fix, \
		learned, \
		autoswitch_journal, \
		gui_lang, \
		useBritishFlag, \
		retype_keys, \
		work_in_remote, \
		work_in_remote_manual, \
		work_in_remote_autoswitch, \
		settings_window, \
		ui_wordlist_sort, \
		enabled, \
		capslock_off, \
		retype_delay_ms, \
		caret_flag, \
		caret_flag_size, \
		caret_flag_place, \
		caret_flag_opacity, \
		caret_flag_brief_ms, \
		caret_flag_pause_ms, \
		brief_on_layout, \
		brief_on_window, \
		brief_on_field, \
		brief_on_click, \
		flag_hide_primary, \
		flag_primary_layout, \
		mouse_flag, \
		mouse_flag_set, \
		mouse_flag_opacity, \
		flag_capslock
	//,inject_delay_after_lang_ms
	template<typename BasicJsonType, nlohmann::detail::enable_if_t<nlohmann::detail::is_basic_json<BasicJsonType>::value, int> = 0>
	void to_json(BasicJsonType& nlohmann_json_j, const ProgramConfig& nlohmann_json_t) {
		NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_TO, FS_PROGRAM_CONFIG_FIELDS_1))
		NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_TO, FS_PROGRAM_CONFIG_FIELDS_2))
	}
	template<typename BasicJsonType, nlohmann::detail::enable_if_t<nlohmann::detail::is_basic_json<BasicJsonType>::value, int> = 0>
	void from_json(const BasicJsonType& nlohmann_json_j, ProgramConfig& nlohmann_json_t) {
		const ProgramConfig nlohmann_json_default_obj{};
		NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_FROM_WITH_DEFAULT, FS_PROGRAM_CONFIG_FIELDS_1))
		NLOHMANN_JSON_EXPAND(NLOHMANN_JSON_PASTE(NLOHMANN_JSON_FROM_WITH_DEFAULT, FS_PROGRAM_CONFIG_FIELDS_2))
	}
#undef FS_PROGRAM_CONFIG_FIELDS_1
#undef FS_PROGRAM_CONFIG_FIELDS_2
}

namespace cfg_details {

	TStatus LoadConfig(ProgramConfig& cfg, bool applyLogLevel) {
		try {

			auto p = ProgramConfig::GetPath_Conf();
			if (!std::filesystem::is_regular_file(p)) {
				// конфиг файла еще нет - считаем что загружены конфигом по-умолчанию.
				RETURN_SUCCESS;
			}

			std::ifstream ifs(p, std::ios::binary);

			json data = json::parse(ifs, nullptr, true, true);
			// Пустое значение (null) - как нет поля, значение по умолчанию: "layouts_info": null, которое записывало окно
			// настроек без файла (до 1.5.6), давало "Bad config" при каждом запуске (ревью 11.10.2026).
			if (data.is_object())
				for (auto it = data.begin(); it != data.end();)
					it = it->is_null() ? data.erase(it) : std::next(it);
			data.get_to(cfg);

			const auto& arr = data["hotkeys"];

			if (arr.is_object()) {
				for (auto& elem : cfg.hotkeysList) {
					auto key = HotKeyTypeName(elem.hkId);
					if (key.empty()) continue;
					auto it = arr.find(key);
					if (it != arr.end()) {
						elem.keys = it.value();
					}
				}
			}

			cfg.NormalizePaths();
			cfg.NormalizeFlags(data.contains("caret_flag_set"));

			// Миграция старого work_in_remote -> work_in_remote_manual + work_in_remote_autoswitch (1.7.0).
			if (!data.contains("work_in_remote_manual") && data.contains("work_in_remote"))
				cfg.work_in_remote_manual = cfg.work_in_remote;
			if (!data.contains("work_in_remote_autoswitch") && data.contains("work_in_remote"))
				cfg.work_in_remote_autoswitch = cfg.work_in_remote;
			cfg.work_in_remote = cfg.work_in_remote_manual || cfg.work_in_remote_autoswitch;

			if (cfg.force_DbgMode && applyLogLevel) {
				SetLogLevel_print_info(LOG_LEVEL_3);
			}


		}
		catch (std::exception& e) {
			LOG_ANY("error load={}", e.what());
			return SW_ERR_JSON;
		}


		RETURN_SUCCESS;
	}


	TStatus Save_conf(const ProgramConfig& gui) {

		// Сначала во временный файл, потом заменой: файл читает и окно настроек (отдельная программа),
		// и оборванная запись не должна оставить половину настроек. Временный файл - свой (у окна - .settings.tmp):
		// общий, если оба пишут сразу, перемешал бы две записи в одну испорченную. И по очереди с окном (ConfigLock).
		ConfigLock lock;
		auto path = ProgramConfig::GetPath_Conf();
		auto tmp = path;
		tmp += L".engine.tmp";
		{
			std::ofstream outp(tmp, std::ios::binary);
			IFS_RET(Save_conf_To_Stream(outp, gui));
			outp.close();
			if (outp.fail()) {
				IFS_RET(SW_ERR_UNKNOWN, L"can't write {}", tmp.wstring());
			}
		}
		// Данные - на диск до замены: MOVEFILE_WRITE_THROUGH надёжна только для самого переименования, и отключение питания
		// сразу после него оставляло вместо настроек файл из нулей - "Bad config" при каждом запуске (ревью 11.10.2026).
		if (HANDLE written = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			written != INVALID_HANDLE_VALUE) {
			FlushFileBuffers(written);
			CloseHandle(written);
		}
		IFW_RET(MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));

		RETURN_SUCCESS;
	}

	bool FileMissesFields(const ProgramConfig& cfg) {
		try {
			auto p = ProgramConfig::GetPath_Conf();
			if (!std::filesystem::is_regular_file(p)) return false;
			std::ifstream ifs(p, std::ios::binary);
			json file = json::parse(ifs, nullptr, true, true);
			std::stringstream ss;
			if (Save_conf_To_Stream(ss, cfg) != TStatus::SW_ERR_SUCCESS) return false;
			json full = json::parse(ss.str());
			for (const auto& [key, value] : full.items()) {
				if (!file.contains(key)) {
					LOG_ANY("config misses {}", LogPlain(key));
					return true;
				}
			}
			const auto& hk = file["hotkeys"];
			for (const auto& [key, value] : full["hotkeys"].items()) {
				if (!hk.is_object() || !hk.contains(key)) {
					LOG_ANY("config misses hotkeys.{}", LogPlain(key));
					return true;
				}
			}
		}
		catch (std::exception& e) {
			LOG_ANY("FileMissesFields: {}", e.what());
		}
		return false;
	}

	TStatus Save_conf_To_Stream(std::ostream& outp, const ProgramConfig& gui) {
		try {
			json data = gui;
			json hk_json;

			for (auto& elem : gui.hotkeysList) {
				auto hk = elem.hkId;
				auto key = HotKeyTypeName(hk);
				if (key.empty()) continue;
				hk_json[key] = elem.keys;
			}

			data["hotkeys"] = hk_json;

			outp << std::setw(2) << data << std::endl;

		}
		catch (std::exception& e) {
			return SW_ERR_JSON;
		}

		RETURN_SUCCESS;
	}
}
