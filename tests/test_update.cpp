// tools\test_update.cmd: src\Update.h - version comparison, update.json written and read back, and one real
// question to GitHub (the latest release of DmitryN71/FluentSwitcher). Opens nothing, shows nothing.
#include "Update.h"
#include "UpdateInstall.h"

#include <cstdio>

static int failed = 0;

static void Check(const char* what, bool ok) {
	printf("%s %s\n", ok ? "ok    " : "FAILED", what);
	if (!ok) failed++;
}

int main(int argc, char** argv) {
	bool offline = false;
	for (int i = 1; i < argc; i++)
		if (strcmp(argv[i], "--offline") == 0) offline = true;
	Check("1.2.0 newer than 1.1.0", Update::IsNewer("1.2.0", "1.1.0"));
	Check("1.0.10 newer than 1.0.9", Update::IsNewer("1.0.10", "1.0.9"));
	Check("1.1 newer than 1.0.9", Update::IsNewer("1.1", "1.0.9"));
	Check("1.1.0 not newer than 1.1", !Update::IsNewer("1.1.0", "1.1"));
	Check("1.1.0 not newer than 1.1.0", !Update::IsNewer("1.1.0", "1.1.0"));
	Check("1.0.9 not newer than 1.1.0", !Update::IsNewer("1.0.9", "1.1.0"));
	Check("2.0.0 newer than 1.9.9", Update::IsNewer("2.0.0", "1.9.9"));
	// A beta is older than the release of its number (06.10.2026: "1.5.0-beta1" read as 1.5.1 before).
	Check("1.5.0 newer than 1.5.0-beta1", Update::IsNewer("1.5.0", "1.5.0-beta1"));
	Check("1.5.0-beta1 not newer than 1.5.0", !Update::IsNewer("1.5.0-beta1", "1.5.0"));
	Check("1.5.0-beta2 newer than 1.5.0-beta1", Update::IsNewer("1.5.0-beta2", "1.5.0-beta1"));
	Check("1.5.0-beta1 not newer than 1.5.0-beta1", !Update::IsNewer("1.5.0-beta1", "1.5.0-beta1"));
	Check("1.5.0-beta1 newer than 1.4.3", Update::IsNewer("1.5.0-beta1", "1.4.3"));
	Check("1.4.3 not newer than 1.5.0-beta1", !Update::IsNewer("1.4.3", "1.5.0-beta1"));
	Check("1.5.1 newer than 1.5.0-beta1", Update::IsNewer("1.5.1", "1.5.0-beta1"));
	Check("1.5.0-beta10 newer than 1.5.0-beta9", Update::IsNewer("1.5.0-beta10", "1.5.0-beta9"));
	Check("1.5.0-beta10 newer than 1.5.0-beta2", Update::IsNewer("1.5.0-beta10", "1.5.0-beta2"));
	// Pre-release stage ordering: test/alpha < beta < rc < release.
	Check("1.6.0-rc1 newer than 1.6.0-beta2", Update::IsNewer("1.6.0-rc1", "1.6.0-beta2"));
	Check("1.6.0-beta2 not newer than 1.6.0-rc1", !Update::IsNewer("1.6.0-beta2", "1.6.0-rc1"));
	Check("1.6.0-beta1 newer than 1.6.0-alpha1", Update::IsNewer("1.6.0-beta1", "1.6.0-alpha1"));
	Check("1.6.0-beta1 newer than 1.6.0-test5", Update::IsNewer("1.6.0-beta1", "1.6.0-test5"));
	Check("1.6.0 newer than 1.6.0-rc1", Update::IsNewer("1.6.0", "1.6.0-rc1"));
	Check("1.6.0-rc1 not newer than 1.6.0", !Update::IsNewer("1.6.0-rc1", "1.6.0"));
	Check("1.6.0-rc2 newer than 1.6.0-rc1", Update::IsNewer("1.6.0-rc2", "1.6.0-rc1"));

	// Strict URL validation (UpdateInstall.h: OurReleaseFile).
	Check("OurReleaseFile: valid setup", Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.6.11/FluentSwitcher-1.6.11-setup.exe"));
	Check("OurReleaseFile: valid beta zip", Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.6.11-beta1/FluentSwitcher-1.6.11-beta1.zip"));
	Check("OurReleaseFile: rejects path traversal /../", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/../../../../evil/repo/releases/download/v1.0/FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects .. in tag", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1..0/FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects percent-encoding", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0/%2e%2eFluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects backslash", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0\\FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects query string", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0/FluentSwitcher-1.0-setup.exe?foo=1"));
	Check("OurReleaseFile: rejects fragment", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0/FluentSwitcher-1.0-setup.exe#frag"));
	Check("OurReleaseFile: rejects @", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0@evil/FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects foreign repo", !Update::OurReleaseFile("https://github.com/Other/FluentSwitcher/releases/download/v1.0/FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects empty tag", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download//FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects non-v tag", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/1.0/FluentSwitcher-1.0-setup.exe"));
	Check("OurReleaseFile: rejects foreign filename", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0/other.exe"));
	Check("OurReleaseFile: rejects extra slash", !Update::OurReleaseFile("https://github.com/DmitryN71/FluentSwitcher/releases/download/v1.0/sub/FluentSwitcher-1.0-setup.exe"));

	// "Update to beta versions": the newest of the list, a pre-release too; drafts are not taken.
	{
		auto release = [](const char* tag, bool prerelease, bool draft) {
			return std::string("{ \"tag_name\": \"") + tag + "\", \"prerelease\": " + (prerelease ? "true" : "false") +
				", \"draft\": " + (draft ? "true" : "false") + ", \"assets\": [ { \"name\": \"FluentSwitcher-" + (tag + 1) +
				"-setup.exe\", \"browser_download_url\": \"https://x/" + tag + "-setup.exe\", \"digest\": \"sha256:AB\" } ] }";
		};
		const std::string list = "[" + release("v1.5.22", false, false) + "," + release("v1.7.0", false, true) + "," +
			release("v1.6.0-beta1", true, false) + "," + release("v1.5.21", false, false) + "]";
		const auto b = Update::FromAnswer(list, true);
		Check("betas: the newest is 1.6.0-beta1 (the draft 1.7.0 is not taken)", b.ok && b.latest == "1.6.0-beta1");
		Check("betas: its installer and checksum", b.setup.url == "https://x/v1.6.0-beta1-setup.exe" && b.setup.sha256 == "ab");
		Check("betas: its page", b.page == std::wstring(Update::kReleasesPage) + L"/tag/v1.6.0-beta1");
		const std::string later = "[" + release("v1.6.0-beta1", true, false) + "," + release("v1.6.0", false, false) + "]";
		Check("betas: the release 1.6.0 is newer than 1.6.0-beta1", Update::FromAnswer(later, true).latest == "1.6.0");
		Check("betas: an empty list - not ok", !Update::FromAnswer("[]", true).ok);
		Check("betas: not a list - not ok", !Update::FromAnswer("{}", true).ok);
		Check("no betas: the one release of releases/latest", Update::FromAnswer(release("v1.5.22", false, false), false).latest == "1.5.22");
	}

	wchar_t temp[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	std::wstring folder = std::wstring(temp) + L"FluentSwitcher-update-test";
	CreateDirectoryW(folder.c_str(), nullptr);
	DeleteFileW(Update::StatePath(folder).c_str());
	Check("no update.json - empty state", Update::Load(folder).checkedAt == 0);
	Update::State s;
	Update::Result fail;
	Update::Apply(s, fail, false);
	Check("a failed automatic check changes nothing", !s.failed && s.checkedAt == 0);
	Update::Apply(s, fail, true);
	Check("a failed manual check is remembered", s.failed);
	Update::Result found{ true, "9.9.9", L"https://github.com/DmitryN71/FluentSwitcher/releases/tag/v9.9.9", "" };
	Update::Apply(s, found, false);
	s.notified = "9.9.9";
	Check("an answer clears the failure", !s.failed && s.latest == "9.9.9" && s.checkedAt > 0);
	Check("9.9.9 is a newer version", Update::NewerKnown(s));
	Check("written", Update::Save(folder, s));
	const Update::State back = Update::Load(folder);
	Check("read back the same", back.checkedAt == s.checkedAt && back.latest == s.latest && back.page == s.page &&
		back.failed == s.failed && back.notified == s.notified);

	// Reminders (1.6.5, Dmitry 21.11.2026: the one note about 1.6.4 was swept away with the others): in 3 days after the
	// last note, 3 notes a version at most; an update.json of 1.6.4 and older (no notified_times) - one note was shown.
	{
		const long long day = Update::kDayMs, t0 = 1'000'000'000'000LL;
		Update::State r;
		r.latest = "9.9.9";
		Check("reminder: no note yet - not a reminder", !Update::RemindDue(r, t0));
		Update::Notified(r, t0);
		Check("reminder: the first note counted", r.notified == "9.9.9" && r.notifiedTimes == 1 && r.notifiedAt == t0);
		Check("reminder: not in 2 days", !Update::RemindDue(r, t0 + 2 * day));
		Check("reminder: in 3 days", Update::RemindDue(r, t0 + 3 * day));
		Update::Notified(r, t0 + 3 * day);
		Update::Notified(r, t0 + 6 * day);
		Check("reminder: 3 notes - no more", r.notifiedTimes == 3 && !Update::RemindDue(r, t0 + 30 * day));
		r.latest = "9.9.10";
		Check("reminder: a newer version - not a reminder, its own first note", !Update::RemindDue(r, t0 + 30 * day));
		Update::Notified(r, t0 + 30 * day);
		Check("reminder: the newer version counts from 1", r.notifiedTimes == 1);
		r.latest = FS_VERSION;
		r.notified = FS_VERSION;
		Check("reminder: this very version - nothing to remind", !Update::RemindDue(r, t0 + 99 * day));
		Check("reminder: written with the counts", Update::Save(folder, r));
		const Update::State rb = Update::Load(folder);
		Check("reminder: read back the counts", rb.notifiedAt == r.notifiedAt && rb.notifiedTimes == r.notifiedTimes);
		{
			std::ofstream old(Update::StatePath(folder), std::ios::binary | std::ios::trunc);
			old << R"({"checked_at":1,"latest":"9.9.9","notified":"9.9.9"})";
		}
		const Update::State ob = Update::Load(folder);
		Check("reminder: an old update.json - one note shown, remind", ob.notifiedTimes == 1 && Update::RemindDue(ob, t0));
	}

	if (!offline) {
		const Update::Result r = Update::Check();
		printf("GitHub: ok=%d latest=%s page=%ls error=%s\n", r.ok, r.latest.c_str(), r.page.c_str(), r.error.c_str());
		Check("GitHub answered with a version", r.ok && !r.latest.empty() && r.latest[0] >= '1' && r.latest[0] <= '9');
		Check("the page is that release's", r.page == L"https://github.com/DmitryN71/FluentSwitcher/releases/tag/v" +
			std::wstring(r.latest.begin(), r.latest.end()));
		// With betas: the newest of the list - not older than the latest release.
		const Update::Result b = Update::Check(true);
		printf("GitHub, with betas: ok=%d latest=%s setup=%s error=%s\n", b.ok, b.latest.c_str(), b.setup.url.c_str(), b.error.c_str());
		Check("with betas: a version not older than the release", b.ok && !Update::IsNewer(r.latest, b.latest));
		// The files of the release for the one-click update (UpdateInstall.h): from 1.5.5 on GitHub gives their SHA-256.
		printf("setup: %s %s\nzip:   %s %s\n", r.setup.url.c_str(), r.setup.sha256.c_str(), r.zip.url.c_str(), r.zip.sha256.c_str());
		auto file = [&](const Update::Asset& a, const char* ending) {
			return a.url.starts_with("https://github.com/DmitryN71/FluentSwitcher/releases/download/v" + r.latest + "/") &&
				a.url.ends_with(ending) && a.sha256.size() == 64 &&
				a.sha256.find_first_not_of("0123456789abcdef") == std::string::npos;
		};
		Check("the installer: its address and checksum", file(r.setup, "-setup.exe"));
		Check("the zip: its address and checksum", file(r.zip, ".zip"));
	}

	DeleteFileW(Update::StatePath(folder).c_str());
	RemoveDirectoryW(folder.c_str());
	printf(failed ? "%d FAILED\n" : "all passed\n", failed);
	return failed ? 1 : 0;
}
