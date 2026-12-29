// tools\test_rules.cmd: the rules file (src\RulesFile.h) on top of the built-in lists (src\Rules.h): what is taken, what
// is left out, and that the engine's checks (AutoSwitch.h, ShortWords.h) see the new lists; where the rules come from
// (rules.json next to the program, rules-github.json) and the download - from a small server of this test on 127.0.0.1.
#include <winsock2.h>
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "RulesFile.h"
#include "AutoSwitch.h"
#include "ShortWords.h"

#include <cstdio>

static int failed = 0;

static void Check(bool ok, const char* what) {
	if (!ok) failed++;
	printf("%s %s\n", ok ? "ok    " : "FAILED", what);
}

static const char* kApp = "1.6.0";

static RulesFile::Result Parse(const char* text) { return RulesFile::Parse(text, kApp); }

static bool SameAsBuiltin(const Rules::Lists& l) {
	const Rules::Lists b = Rules::Builtin();
	return l.shortEn == b.shortEn && l.shortRu == b.shortRu && l.keepEn == b.keepEn && l.keepRu == b.keepRu &&
		l.exceptEn == b.exceptEn && l.exceptRu == b.exceptRu &&
		l.dottedRu == b.dottedRu && l.alnumEn == b.alnumEn && l.slashedEn == b.slashedEn && l.slashedRu == b.slashedRu &&
		l.numberEn == b.numberEn && l.numberRu == b.numberRu && l.zones == b.zones &&
		l.neutralEn == b.neutralEn && l.notWordRu == b.notWordRu;
}

static auto notWord = [](const std::wstring&) { return SpellCheck::Result::NotWord; };

static bool Usb() { return AutoSwitch::KnownShort(L"ГЫИ", L"USB", L"ru-RU", L"en-US", notWord); }

// HTTP on 127.0.0.1: path - answer (code and body); other paths - 404.
struct Server {
	SOCKET listener = INVALID_SOCKET;
	int port = 0;
	std::map<std::string, std::pair<int, std::string>> answers;
	std::atomic<int> requests{ 0 };
	std::thread thread;

	bool Start() {
		WSADATA wsa;
		if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
		listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		if (bind(listener, (sockaddr*)&a, sizeof(a)) != 0 || listen(listener, 4) != 0) return false;
		int size = sizeof(a);
		getsockname(listener, (sockaddr*)&a, &size);
		port = ntohs(a.sin_port);
		thread = std::thread([this] {
			for (;;) {
				SOCKET c = accept(listener, nullptr, nullptr);
				if (c == INVALID_SOCKET) return;
				std::string request;
				char b[2048];
				int got;
				while (request.find("\r\n\r\n") == std::string::npos && (got = recv(c, b, sizeof(b), 0)) > 0)
					request.append(b, got);
				const size_t from = request.find(' ') + 1, to = request.find(' ', from);
				const std::string path = request.substr(from, to - from);
				requests++;
				const auto it = answers.find(path);
				const int code = it == answers.end() ? 404 : it->second.first;
				const std::string body = it == answers.end() ? "not found" : it->second.second;
				const std::string answer = "HTTP/1.0 " + std::to_string(code) + " X\r\nContent-Length: " +
					std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
				send(c, answer.data(), (int)answer.size(), 0);
				shutdown(c, SD_BOTH);
				closesocket(c);
			}
		});
		return true;
	}
	std::wstring Url(const char* path) const {
		const std::string u = "http://127.0.0.1:" + std::to_string(port) + path;
		return std::wstring(u.begin(), u.end());
	}
	~Server() {
		if (listener != INVALID_SOCKET) closesocket(listener);
		if (thread.joinable()) thread.join();
		WSACleanup();
	}
};

static void Write(const std::wstring& path, const std::string& text) {
	std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

static std::string Read(const std::wstring& path) {
	std::string text;
	RulesFile::ReadText(path, text);
	return text;
}

static std::string RulesText(const char* version, const char* word) {
	return std::string("{ \"schema\": 1, \"version\": \"") + version + "\", \"lists\": { \"short_en\": { \"add\": [\"" + word +
		"\"] } } }";
}

// Where the rules come from, and the download.
static void Sources() {
	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	const std::wstring folder = std::wstring(temp) + L"SimpleSwitcher-test\\rules-folder";
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	const std::wstring local = RulesFile::LocalPath(folder), cache = RulesFile::CachePath(folder);

	auto l = RulesFile::Load(folder, true, kApp);
	Check(l.source == RulesFile::Source::Builtin && SameAsBuiltin(Rules::Current()), "no files - the built-in lists");

	Write(cache, RulesText("cache-1", "zzcache"));
	l = RulesFile::Load(folder, true, kApp);
	Check(l.source == RulesFile::Source::Cache && l.version == "cache-1" && Rules::Current().shortEn.contains(L"zzcache"),
	      "rules-github.json - taken");
	l = RulesFile::Load(folder, false, kApp);
	Check(l.source == RulesFile::Source::Builtin && SameAsBuiltin(Rules::Current()),
	      "\"update rules\" off - rules-github.json is not taken, the built-in lists");

	Write(local, RulesText("local-1", "zzlocal"));
	l = RulesFile::Load(folder, true, kApp);
	Check(l.source == RulesFile::Source::Local && Rules::Current().shortEn.contains(L"zzlocal") &&
	          !Rules::Current().shortEn.contains(L"zzcache"), "rules.json next to the program wins over rules-github.json");
	l = RulesFile::Load(folder, false, kApp);
	Check(l.source == RulesFile::Source::Local, "rules.json - taken with \"update rules\" off too");
	const auto f0 = RulesFile::Refresh(folder, kApp, { L"http://127.0.0.1:1/rules.json" });
	Check(!f0.ok && RulesFile::Current() == RulesFile::Source::Local, "rules.json next to the program - nothing downloaded");

	Write(local, "{ broken");
	l = RulesFile::Load(folder, true, kApp);
	Check(l.source == RulesFile::Source::Cache && l.notes.size() == 1 && l.notes[0].starts_with("rules.json"),
	      "a broken rules.json - as if there is none (noted in the log)");
	std::filesystem::remove(local);

	Server server;
	if (!server.Start()) {
		Check(false, "the test server on 127.0.0.1");
		return;
	}
	server.answers["/rules.json"] = { 200, RulesText("net-1", "zznet") };
	server.answers["/broken.json"] = { 200, "{ \"schema\": 9, \"version\": \"x\", \"lists\": {} }" };
	server.answers["/error.json"] = { 500, "oops" };

	const long long before = RulesFile::CacheTime(folder);
	Sleep(20);
	auto f = RulesFile::Refresh(folder, kApp, { server.Url("/rules.json") });
	Check(f.ok && f.changed && f.version == "net-1" && Read(cache) == RulesText("net-1", "zznet") &&
	          Rules::Current().shortEn.contains(L"zznet") && RulesFile::Current() == RulesFile::Source::Cache,
	      "downloaded - into rules-github.json and taken");
	Check(RulesFile::CacheTime(folder) > before, "the time of rules-github.json - when it was got");
	const Rules::Lists* lists = &Rules::Current();
	f = RulesFile::Refresh(folder, kApp, { server.Url("/rules.json") });
	Check(f.ok && !f.changed && &Rules::Current() == lists, "the same file again - the lists are not set again");

	f = RulesFile::Refresh(folder, kApp, { server.Url("/beta.json"), server.Url("/rules.json") });
	Check(f.ok && f.version == "net-1", "no beta file (404) - rules.json");
	f = RulesFile::Refresh(folder, kApp, { server.Url("/broken.json") });
	Check(!f.ok && Read(cache) == RulesText("net-1", "zznet") && Rules::Current().shortEn.contains(L"zznet"),
	      "a file not taken - rules-github.json and the lists stay");
	const int asked = server.requests;
	f = RulesFile::Refresh(folder, kApp, { server.Url("/error.json"), server.Url("/rules.json") });
	Check(!f.ok && f.error == "GitHub answered 500" && server.requests == asked + 1,
	      "500 - an error, the next address is not asked");
	f = RulesFile::Refresh(folder, kApp, { L"http://127.0.0.1:1/rules.json" });
	Check(!f.ok && !f.error.empty() && Rules::Current().shortEn.contains(L"zznet"), "no answer - the lists stay");

	Check(RulesFile::Addresses(false).size() == 1 && RulesFile::Addresses(true).size() == 2 &&
	          RulesFile::Addresses(true)[0] == RulesFile::kBetaAddress, "betas ask rules-beta.json first");
	Check(RulesFile::IsBeta("1.6.0-beta1") && !RulesFile::IsBeta("1.6.0"), "1.6.0-beta1 is a beta, 1.6.0 is not");

	// Deferred apply (GUI thread): Refresh(..., applyNow = false) does not touch Rules::Current() until ApplyRefreshed.
	{
		Rules::Set(Rules::Builtin());
		RulesFile::Current() = RulesFile::Source::Builtin;
		server.answers["/deferred.json"] = { 200, RulesText("net-2", "zzdefer") };
		auto fd = RulesFile::Refresh(folder, kApp, { server.Url("/deferred.json") }, false, false);
		Check(fd.ok && fd.changed && !Rules::Current().shortEn.contains(L"zzdefer"),
		      "deferred Refresh does not apply on background thread");
		Check(!RulesFile::ApplyRefreshed(fd, folder, false) && !Rules::Current().shortEn.contains(L"zzdefer"),
		      "ApplyRefreshed skips when update_rules was turned off");
		fd = RulesFile::Refresh(folder, kApp, { server.Url("/deferred.json") }, false, false);
		Write(local, RulesText("local-2", "zzloc"));
		Check(!RulesFile::ApplyRefreshed(fd, folder, true) && !Rules::Current().shortEn.contains(L"zzdefer"),
		      "ApplyRefreshed skips when local rules.json appeared");
		std::filesystem::remove(local);
		fd = RulesFile::Refresh(folder, kApp, { server.Url("/deferred.json") }, false, false);
		Check(RulesFile::ApplyRefreshed(fd, folder, true) && Rules::Current().shortEn.contains(L"zzdefer") &&
		          RulesFile::Current() == RulesFile::Source::Cache,
		      "ApplyRefreshed applies on GUI thread when enabled and no local file");
	}
	Rules::Set(Rules::Builtin());
	RulesFile::Current() = RulesFile::Source::Builtin;
	std::filesystem::remove_all(folder);
}

int main() {
	SetConsoleOutputCP(CP_UTF8);

	// Files that are not taken: the built-in lists stay.
	for (const auto& [text, what] : std::vector<std::pair<const char*, const char*>>{
	         { "", "an empty file - not taken" },
	         { "{ \"schema\": 1, \"version\": \"x\", \"lists\": { ", "broken JSON - not taken" },
	         { "[1, 2]", "not an object - not taken" },
	         { "{ \"version\": \"x\", \"lists\": {} }", "no schema - not taken" },
	         { "{ \"schema\": 2, \"version\": \"x\", \"lists\": {} }", "schema 2 - not taken" },
	         { "{ \"schema\": 1, \"lists\": {} }", "no version - not taken" },
	         { "{ \"schema\": 1, \"version\": \"\", \"lists\": {} }", "an empty version - not taken" },
	         { "{ \"schema\": 1, \"version\": \"x\", \"min_app\": \"9.0.0\", \"lists\": {} }", "min_app 9.0.0 - not taken" },
	         { "{ \"schema\": 1, \"version\": \"x\", \"min_app\": 1, \"lists\": {} }", "min_app a number - not taken" },
	         { "{ \"schema\": 1, \"version\": \"x\" }", "no lists - not taken" },
	     }) {
		const auto r = Parse(text);
		Check(!r.ok && !r.error.empty() && SameAsBuiltin(r.lists), what);
	}

	// Taken.
	{
		const auto r = Parse("{ \"schema\": 1, \"version\": \"2026.11.05.1\", \"min_app\": \"1.6.0\", \"lists\": {} }");
		Check(r.ok && SameAsBuiltin(r.lists) && r.added == 0 && r.removed == 0, "no changes - the built-in lists");
		Check(r.version == "2026.11.05.1" && r.lists.version == L"2026.11.05.1", "the version is kept");
	}
	Check(Parse("{ \"schema\": 1, \"version\": \"x\", \"min_app\": \"1.6.0-beta1\", \"lists\": {} }").ok,
	      "min_app 1.6.0-beta1 for 1.6.0 - taken");
	Check(RulesFile::Parse("{ \"schema\": 1, \"version\": \"x\", \"min_app\": \"1.6.0\", \"lists\": {} }", "1.6.0-beta1").ok == false,
	      "min_app 1.6.0 for 1.6.0-beta1 - not taken");
	{
		const auto r = Parse("{ \"schema\": 1, \"version\": \"x\", \"future\": true, \"lists\": { \"emoji\": { \"add\": [\"x\"] }, "
		                     "\"short_en\": { \"add\": [\"zzq\"], \"later\": [1] } } }");
		Check(r.ok && r.lists.shortEn.contains(L"zzq") && r.added == 1, "unknown keys and lists are passed over");
	}

	// Words that do not fit are left out one by one.
	{
		const auto r = Parse(R"({ "schema": 1, "version": "x", "lists": {
			"short_en": { "add": ["Rdpx", "рдп", "a b", "", "abcdefghijklmnopqrstuvwxyzabcdefg", "x1", 5, "goodone"] },
			"short_ru": { "add": ["ббб", "bbb", "Ббб"] },
			"dotted_ru": { "add": ["с.г.", ".д", "т..д", "тд", "д.т"] },
			"number_ru": { "add": ["прим", "примеч"] },
			"zones": { "add": ["kzx", "m4b", "a-b"] }
		} })");
		Check(r.ok, "a file with bad words - taken");
		Check(r.lists.shortEn.contains(L"goodone") && !r.lists.shortEn.contains(L"rdpx") &&
		          !r.lists.shortEn.contains(L"x1"), "short_en: only the good word");
		Check(r.lists.shortRu.contains(L"ббб") && r.lists.shortRu.size() == Rules::Builtin().shortRu.size() + 1,
		      "short_ru: Cyrillic lower case only");
		Check(r.lists.dottedRu.contains(L"с.г.") && r.lists.dottedRu.contains(L"д.т") &&
		          r.lists.dottedRu.size() == Rules::Builtin().dottedRu.size() + 2, "dotted_ru: with a dot, not two in a row");
		Check(r.lists.numberRu.contains(L"прим") && !r.lists.numberRu.contains(L"примеч"), "number_ru: four letters at most");
		Check(r.lists.zones.contains(L"kzx") && r.lists.zones.contains(L"m4b") && !r.lists.zones.contains(L"a-b"),
		      "zones: letters and digits");
		Check(r.skipped.size() == 14 && r.added == 7, "14 words left out, 7 added");
	}
	{
		std::string many = "{ \"schema\": 1, \"version\": \"x\", \"lists\": { \"short_en\": { \"add\": [";
		for (int i = 0; i < 2100; i++) {
			std::string w;
			for (int n = i; ; n /= 26) {
				w += (char)('a' + n % 26);
				if (n < 26) break;
			}
			many += (i ? ",\"zq" : "\"zq") + w + "\"";
		}
		many += "] } } }";
		const auto r = Parse(many.c_str());
		Check(r.ok && r.lists.shortEn.size() == Rules::Builtin().shortEn.size() + RulesFile::kMaxWords,
		      "no more than 2000 words a list");
	}
	{
		const auto r = Parse("{ \"schema\": 1, \"version\": \"x\", \"lists\": { \"short_en\": { \"add\": [\"zzq\", \"usb\"], "
		                     "\"remove\": [\"zzq\", \"usb\", \"nosuch\"] } } }");
		Check(r.ok && !r.lists.shortEn.contains(L"zzq") && !r.lists.shortEn.contains(L"usb"), "remove wins over add");
		Check(r.removed == 1 && r.added == 0, "counted: one removed, none added");
	}

	// The engine sees the lists.
	Check(Usb(), "built-in: ГЫИ - USB");
	{
		const auto r = Parse(R"({ "schema": 1, "version": "test", "lists": {
			"short_en": { "add": ["zzq"], "remove": ["usb"] },
			"keep_en": { "add": ["ok2"] },
			"except_en": { "add": ["ofc"] },
			"except_ru": { "add": ["щас"] },
			"dotted_ru": { "add": ["с.г."] },
			"zones": { "add": ["kzx"] },
			"not_word_ru": { "add": ["щл"] },
			"neutral_en": { "add": ["yay"] },
			"number_en": { "add": ["vv"] }
		} })");
		Check(r.ok, "the test file is taken");
		Rules::Set(r.lists);
		Check(Rules::Current().version == L"test", "Rules::Current - the new lists");
		Check(!Usb(), "removed: ГЫИ - USB no more");
		Check(AutoSwitch::KnownShort(L"ЯЯЙ", L"ZZQ", L"ru-RU", L"en-US", notWord), "added: ЯЯЙ - ZZQ");
		Check(AutoSwitch::RuleExcepted(L"щас", L"ofc") && AutoSwitch::Skip(L"щас", L"ofc", 2, {}) != nullptr,
		      "except_ru/en: blocks switching over Windows dictionaries");
		Check(AutoSwitch::RuleExceptedEarly(L"щас", L"ofc"), "except_ru/en: blocks early switching");
		Check(AutoSwitch::Forced(L"щас", L"ofc", { L"ofc" }), "user Always switch still wins over except_ru/en");
		Check(AutoSwitch::KnownShort(L"c/u/", L"с.г.", L"en-US", L"ru-RU", notWord), "added: c/u/ - с.г.");
		Check(AutoSwitch::Address(L"фюляч", L"a.kzx"), "added: фюляч - a.kzx");
		Check(!AutoSwitch::Address(L"фюляч", L"a.kzy"), "not added: a.kzy");
		Check(ShortWords::NotWord(L"щл", L"ru-RU") && ShortWords::NotWord(L"еру", L"ru-RU"), "not_word_ru: щл and еру");
		Check(ShortWords::Neutral(L"yay", L"en-US"), "neutral_en: yay");
		Check(Rules::Current().numberEn.contains(L"vv"), "number_en: vv");
		// "Не переключать" of the user wins: the engine checks it next to KnownShort (WorkerImplement.cpp).
		const bool known = AutoSwitch::KnownShort(L"ЯЯЙ", L"ZZQ", L"ru-RU", L"en-US", notWord);
		Check(known && AutoSwitch::Excepted(L"ЯЯЙ", L"ZZQ", { L"zzq" }), "the user's exception covers an added word");
		Rules::Set(Rules::Builtin());
		Check(Usb() && !AutoSwitch::KnownShort(L"ЯЯЙ", L"ZZQ", L"ru-RU", L"en-US", notWord), "built-in again");
	}

	Sources();

	printf(failed ? "\n%d FAILED\n" : "\nall passed\n", failed);
	return failed ? 1 : 0;
}
