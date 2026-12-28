/*
NetPoP: automatic updates.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The new version is the latest release of the repository on GitHub. It must have the tag "v<version>" and
the file "NetPoP-<version>-win64.zip", as made by tools/make_release.sh. The connection is encrypted, and the
file is only used if it has the SHA-256 that GitHub gives for it.

Everything happens in the folder "netpop-update", next to the program:
	package.zip  what is downloaded
	new          its files
	old          the files that were replaced. Windows allows moving a program that is running, but not deleting it:
	             the next start deletes them.
	installing   it only exists while the files are being replaced. If it is still there at the start, something
	             interrupted it, and the old files are put back.
*/
#include "../common.h"
#include "net.h"
#include "net_cli.h"
#include "net_game.h"
#include "net_update.h"

byte net_update_enabled = 1;

#ifndef _WIN32

void net_update_start(void) {}
void net_update_setting_changed(void) {}
void net_update_tick(void) {}
const char* net_update_get_text(void) { return ""; }

#else

#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

#ifdef NETPOP_UPDATE_TEST // only for testing: an address of this computer instead of GitHub
#define LATEST_URL NETPOP_UPDATE_TEST "/latest"
#define DOWNLOAD_URL NETPOP_UPDATE_TEST "/download"
#else
#define LATEST_URL "https://api.github.com/repos/" NETPOP_REPOSITORY "/releases/latest"
#define DOWNLOAD_URL "https://github.com/" NETPOP_REPOSITORY "/releases/download"
#endif

#define PATH_SIZE 1024
#define MAX_INFO_SIZE (1024 * 1024)
#define MAX_PACKAGE_SIZE (300 * 1024 * 1024)
#define TIMEOUT_MS 15000
#define CLEAN_TRIES 20

typedef enum {
	STATE_NONE,        // nothing to do, or nothing could be done
	STATE_DOWNLOADING,
	STATE_READY,       // it can be installed
	STATE_ONLY_NOTICE, // there is a new version, but this program can't install it
} state_type;

static SDL_atomic_t state;
static SDL_atomic_t percent;
static SDL_atomic_t cancelled;
static SDL_Thread* thread = NULL;
static char new_version[24]; // written before "state" changes
static wchar_t game_folder[PATH_SIZE]; // with a backslash at the end
static wchar_t work_folder[PATH_SIZE];
static HANDLE lock = INVALID_HANDLE_VALUE; // so that two games of the same folder don't update at the same time
static bool saved_choice = true;

// ---- Files ----

static bool join_path(wchar_t* path, const wchar_t* folder, const wchar_t* name) {
	size_t a = wcslen(folder), b = wcslen(name);
	if (a + b + 2 > PATH_SIZE) return false;
	memmove(path, folder, a * sizeof(wchar_t));
	if (a > 0 && path[a - 1] != L'\\') path[a++] = L'\\';
	memcpy(path + a, name, (b + 1) * sizeof(wchar_t));
	return true;
}

static bool path_exists(const wchar_t* path) {
	return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static bool make_folder(const wchar_t* path) {
	return CreateDirectoryW(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}

static bool is_dots(const wchar_t* name) {
	return wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0;
}

// Links are deleted, but not what they point to.
static bool delete_tree(const wchar_t* folder) {
	wchar_t path[PATH_SIZE];
	WIN32_FIND_DATAW found;
	bool ok = true;
	if (!path_exists(folder)) return true;
	if (!join_path(path, folder, L"*")) return false;
	HANDLE search = FindFirstFileW(path, &found);
	if (search != INVALID_HANDLE_VALUE) {
		do {
			if (is_dots(found.cFileName)) continue;
			bool is_folder = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
			bool is_link = (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
			if (!join_path(path, folder, found.cFileName)) ok = false;
			else if (is_folder && !is_link) ok = delete_tree(path) && ok;
			else ok = (is_folder ? RemoveDirectoryW(path) : DeleteFileW(path)) && ok;
		} while (FindNextFileW(search, &found));
		FindClose(search);
	}
	return RemoveDirectoryW(folder) && ok;
}

// Moves every file of a folder to another one. The files that were there go to "backup", if it isn't NULL.
static bool move_tree(const wchar_t* from, const wchar_t* to, const wchar_t* backup) {
	wchar_t source[PATH_SIZE], target[PATH_SIZE], saved[PATH_SIZE] = L"";
	WIN32_FIND_DATAW found;
	if (!make_folder(to) || (backup != NULL && !make_folder(backup))) return false;
	if (!join_path(source, from, L"*")) return false;
	HANDLE search = FindFirstFileW(source, &found);
	if (search == INVALID_HANDLE_VALUE) return false;
	bool ok = true;
	do {
		if (is_dots(found.cFileName)) continue;
		ok = join_path(source, from, found.cFileName) && join_path(target, to, found.cFileName)
			&& (backup == NULL || join_path(saved, backup, found.cFileName));
		if (!ok) break;
		if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
			ok = move_tree(source, target, backup != NULL ? saved : NULL);
		} else {
			// The player may have changed this one, and the options that it doesn't have use their default value.
			if (backup != NULL && _wcsicmp(found.cFileName, L"NetPoP.ini") == 0 && path_exists(target)) continue;
			if (backup != NULL && path_exists(target)) ok = MoveFileExW(target, saved, 0);
			ok = ok && MoveFileExW(source, target, MOVEFILE_REPLACE_EXISTING);
		}
	} while (ok && FindNextFileW(search, &found));
	FindClose(search);
	return ok;
}

// Deletes what the last update has left. That program may still be closing.
static bool clean(void) {
	wchar_t marker[PATH_SIZE], old[PATH_SIZE];
	if (!join_path(marker, work_folder, L"installing") || !join_path(old, work_folder, L"old")) return false;
	if (path_exists(marker)) {
		net_log("The last update was interrupted: going back to the previous files");
		if (path_exists(old) && !move_tree(old, game_folder, NULL)) return false;
		DeleteFileW(marker);
	}
	for (int i = 0; i < CLEAN_TRIES; ++i) {
		if (delete_tree(work_folder)) return true;
		if (SDL_AtomicGet(&cancelled)) return false;
		SDL_Delay(500);
	}
	return false;
}

static bool take_lock(void) {
	wchar_t path[PATH_SIZE];
	if (!join_path(path, game_folder, L"netpop-update.lock")) return false;
	lock = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, NULL);
	return lock != INVALID_HANDLE_VALUE;
}

static void release_lock(void) {
	if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
	lock = INVALID_HANDLE_VALUE;
}

// ---- Download ----

typedef bool receive_type(void* data, const byte* bytes, DWORD count);

static bool http_get(const char* url, receive_type* receive, void* data) {
	wchar_t wide_url[1024], host[256], path[1024];
	if (MultiByteToWideChar(CP_UTF8, 0, url, -1, wide_url, COUNT(wide_url)) == 0) return false;
	URL_COMPONENTS parts = {.dwStructSize = sizeof(parts), .lpszHostName = host, .dwHostNameLength = COUNT(host),
		.lpszUrlPath = path, .dwUrlPathLength = COUNT(path)};
	if (!WinHttpCrackUrl(wide_url, 0, 0, &parts)) return false;
	bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
#ifndef NETPOP_UPDATE_TEST
	if (!secure) return false;
#endif
	bool ok = false;
	// Windows checks the certificate, and never follows a redirection from https to http.
	HINTERNET session = WinHttpOpen(L"NetPoP/" NETPOP_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
	HINTERNET connection = session != NULL ? WinHttpConnect(session, host, parts.nPort, 0) : NULL;
	HINTERNET request = connection != NULL ? WinHttpOpenRequest(connection, L"GET", path, NULL, WINHTTP_NO_REFERER,
		WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0) : NULL;
	DWORD status = 0, status_size = sizeof(status);
	if (request != NULL
		&& WinHttpSetTimeouts(request, TIMEOUT_MS, TIMEOUT_MS, TIMEOUT_MS, TIMEOUT_MS)
		&& WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, NULL, 0, 0, 0)
		&& WinHttpReceiveResponse(request, NULL)
		&& WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
			&status, &status_size, WINHTTP_NO_HEADER_INDEX)
		&& status == 200) {
		static byte buffer[64 * 1024]; // there is only one thread
		DWORD count = 0;
		while ((ok = !SDL_AtomicGet(&cancelled) && WinHttpReadData(request, buffer, sizeof(buffer), &count)) && count > 0) {
			if (!receive(data, buffer, count)) { ok = false; break; }
		}
	}
	if (request != NULL) WinHttpCloseHandle(request);
	if (connection != NULL) WinHttpCloseHandle(connection);
	if (session != NULL) WinHttpCloseHandle(session);
	return ok;
}

typedef struct {
	char* text;
	size_t length;
} info_type;

static bool receive_info(void* data, const byte* bytes, DWORD count) {
	info_type* info = data;
	if (info->length + count > MAX_INFO_SIZE) return false;
	memcpy(info->text + info->length, bytes, count);
	info->length += count;
	info->text[info->length] = '\0';
	return true;
}

typedef struct {
	FILE* file;
	BCRYPT_HASH_HANDLE hash;
	size_t received, size;
} package_type;

static bool receive_package(void* data, const byte* bytes, DWORD count) {
	package_type* package = data;
	package->received += count;
	if (package->received > package->size) return false;
	SDL_AtomicSet(&percent, (int)(package->received * 100 / package->size));
	return fwrite(bytes, 1, count, package->file) == count && BCryptHashData(package->hash, (PUCHAR)bytes, count, 0) >= 0;
}

static bool download_package(const char* url, const wchar_t* path, size_t size, const char* sha256) {
	package_type package = {.size = size};
	BCRYPT_ALG_HANDLE algorithm = NULL;
	byte digest[32];
	char text[65] = "";
	package.file = _wfopen(path, L"wb");
	if (package.file == NULL) return false;
	bool ok = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0
		&& BCryptCreateHash(algorithm, &package.hash, NULL, 0, NULL, 0, 0) >= 0
		&& http_get(url, receive_package, &package)
		&& BCryptFinishHash(package.hash, digest, sizeof(digest), 0) >= 0;
	if (package.hash != NULL) BCryptDestroyHash(package.hash);
	if (algorithm != NULL) BCryptCloseAlgorithmProvider(algorithm, 0);
	ok = fclose(package.file) == 0 && ok;
	if (!ok) return false;
	for (int i = 0; i < 32; ++i) snprintf(text + 2 * i, 3, "%02x", digest[i]);
	if (package.received == size && strcmp(text, sha256) == 0) return true;
	net_log("The downloaded update is not correct: it won't be used");
	return false;
}

// ---- What GitHub says ----

// Finds "key": and returns what follows, or NULL. Quotes inside texts are written \", so they can't be confused with a key.
static const char* find_key(const char* json, const char* key) {
	char quoted[40];
	snprintf(quoted, sizeof(quoted), "\"%s\"", key);
	const char* found = json;
	while ((found = strstr(found, quoted)) != NULL) {
		found += strlen(quoted);
		const char* after = found + strspn(found, " ");
		if (*after == ':') return after + 1 + strspn(after + 1, " ");
	}
	return NULL;
}

static bool get_text(const char* json, const char* key, char* text, size_t size) {
	const char* value = find_key(json, key);
	if (value == NULL || *value != '"') return false;
	size_t length = strcspn(++value, "\"");
	if (length >= size) return false;
	memcpy(text, value, length);
	text[length] = '\0';
	return true;
}

// Returns true if a version like "1.2.1" is newer than another one.
static bool is_newer(const char* a, const char* b) {
	while (*a != '\0' || *b != '\0') {
		char *end_a, *end_b;
		long number_a = strtol(a, &end_a, 10), number_b = strtol(b, &end_b, 10);
		if (number_a != number_b) return number_a > number_b;
		a = *end_a == '.' ? end_a + 1 : "";
		b = *end_b == '.' ? end_b + 1 : "";
	}
	return false;
}

// Finds the package in the list of files of the release.
static bool find_package(const char* json, const char* file_name, size_t* size, char* sha256) {
	char name[80], digest[80];
	const char* asset = find_key(json, "assets");
	while (asset != NULL && (asset = find_key(asset, "name")) != NULL) {
		if (*asset != '"') continue;
		size_t length = strcspn(asset + 1, "\"");
		if (length >= sizeof(name)) continue;
		memcpy(name, asset + 1, length);
		name[length] = '\0';
		if (strcmp(name, file_name) != 0) continue;
		const char* number = find_key(asset, "size");
		if (number == NULL || !get_text(asset, "digest", digest, sizeof(digest))) return false;
		*size = (size_t)strtoul(number, NULL, 10);
		if (*size == 0 || *size > MAX_PACKAGE_SIZE || strncmp(digest, "sha256:", 7) != 0 || strlen(digest) != 7 + 64) return false;
		memcpy(sha256, digest + 7, 65);
		return true;
	}
	return false;
}

// ---- Everything together ----

// Windows 10 and 11 bring a program that can open .zip files.
static bool extract(void) {
	wchar_t program[PATH_SIZE], command[] = L"tar.exe -xf package.zip -C new";
	UINT length = GetSystemDirectoryW(program, PATH_SIZE - 16);
	if (length == 0 || length >= PATH_SIZE - 16) return false;
	wcscat(program, L"\\tar.exe");
	STARTUPINFOW startup = {.cb = sizeof(startup)};
	PROCESS_INFORMATION process;
	if (!CreateProcessW(program, command, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, work_folder, &startup, &process)) return false;
	DWORD code = 1;
	WaitForSingleObject(process.hProcess, 120000);
	GetExitCodeProcess(process.hProcess, &code); // it isn't 0 if it is still working
	if (code == STILL_ACTIVE) TerminateProcess(process.hProcess, 1);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return code == 0;
}

// The package has a single folder with everything inside.
static bool get_new_folder(wchar_t* folder) {
	wchar_t path[PATH_SIZE], name[64];
	MultiByteToWideChar(CP_UTF8, 0, new_version, -1, path, COUNT(path));
	_snwprintf(name, COUNT(name), L"new\\NetPoP-%ls-win64", path);
	return join_path(folder, work_folder, name) && join_path(path, folder, L"NetPoP.exe") && path_exists(path);
}

static state_type look_for_update(void) {
	char tag[24], file_name[64], url[256], sha256[65];
	wchar_t path[PATH_SIZE];
	size_t size = 0;
	// The folder of the source code is not touched: it would get mixed with the files of the package.
	bool can_install = !net_config.dedicated && join_path(path, game_folder, L".git") && !path_exists(path) && take_lock();
	if (can_install && !clean()) return STATE_NONE; // the next time

	info_type info = {.text = malloc(MAX_INFO_SIZE + 1)};
	if (info.text == NULL) return STATE_NONE;
	info.text[0] = '\0';
	bool found = http_get(LATEST_URL, receive_info, &info) && get_text(info.text, "tag_name", tag, sizeof(tag));
	const char* version = tag + (found && tag[0] == 'v' ? 1 : 0);
	if (!found) {
		net_log("Could not look for updates");
	} else {
		found = version[0] != '\0' && strspn(version, "0123456789.") == strlen(version) && is_newer(version, NETPOP_VERSION);
	}
	if (found) {
		snprintf(file_name, sizeof(file_name), "NetPoP-%s-win64.zip", version);
		snprintf(url, sizeof(url), "%s/%s/%s", DOWNLOAD_URL, tag, file_name);
		snprintf(new_version, sizeof(new_version), "%s", version);
		found = find_package(info.text, file_name, &size, sha256);
	}
	free(info.text);
	if (!found) return STATE_NONE;

	net_log("NetPoP %s is available: https://github.com/" NETPOP_REPOSITORY "/releases", new_version);
	if (!can_install) return STATE_ONLY_NOTICE;
	SDL_AtomicSet(&state, STATE_DOWNLOADING);
	bool ok = make_folder(work_folder)
		&& join_path(path, work_folder, L"new") && make_folder(path)
		&& join_path(path, work_folder, L"package.zip") && download_package(url, path, size, sha256)
		&& extract() && get_new_folder(path);
	if (ok) return STATE_READY;
	if (SDL_AtomicGet(&cancelled)) return STATE_NONE;
	net_log("Could not download the update");
	return STATE_ONLY_NOTICE;
}

static int SDLCALL update_thread(void* data) {
	(void)data;
	state_type result = look_for_update();
	if (result != STATE_READY) release_lock();
	SDL_AtomicSet(&state, result);
	return 0;
}

static void start_thread(void) {
	if (thread != NULL) {
		SDL_WaitThread(thread, NULL); // it was cancelled
		release_lock();
	}
	SDL_AtomicSet(&cancelled, 0);
	SDL_AtomicSet(&state, STATE_NONE);
	SDL_AtomicSet(&percent, 0);
	thread = SDL_CreateThread(update_thread, "update", NULL);
}

void net_update_start(void) {
	net_update_enabled = net_config.updates != 0;
	saved_choice = net_update_enabled;
	DWORD length = GetModuleFileNameW(NULL, game_folder, PATH_SIZE);
	if (length == 0 || length >= PATH_SIZE) return;
	wchar_t* end = wcsrchr(game_folder, L'\\');
	if (end == NULL) return;
	end[1] = L'\0';
	if (!join_path(work_folder, game_folder, L"netpop-update")) return;
	if (net_update_enabled) start_thread();
}

void net_update_setting_changed(void) {
	if (net_update_enabled == saved_choice) return;
	saved_choice = net_update_enabled;
	net_config.updates = net_update_enabled;
	net_game_save_config();
	if (work_folder[0] == L'\0') return;
	if (net_update_enabled) start_thread();
	else SDL_AtomicSet(&cancelled, 1);
}

// Opens the new version with the same options. If the player has already been in the room of the options, it doesn't go back.
static bool open_new_version(void) {
	wchar_t program[PATH_SIZE];
	wchar_t alone[] = L"NetPoP.exe";
	if (!join_path(program, game_folder, L"NetPoP.exe")) return false;
	wchar_t* command = net_config.started_online && !net_was_refused_by_version() ? alone : _wcsdup(GetCommandLineW());
	STARTUPINFOW startup = {.cb = sizeof(startup)};
	PROCESS_INFORMATION process;
	if (!CreateProcessW(program, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) return false;
	AllowSetForegroundWindow(process.dwProcessId);
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return true;
}

void net_update_tick(void) {
	if (!net_update_enabled || SDL_AtomicGet(&state) != STATE_READY) return;
	wchar_t marker[PATH_SIZE], old[PATH_SIZE], folder[PATH_SIZE];
	bool ok = false;
	if (get_new_folder(folder) && join_path(old, work_folder, L"old") && join_path(marker, work_folder, L"installing")) {
		HANDLE file = CreateFileW(marker, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
		if (file != INVALID_HANDLE_VALUE) {
			CloseHandle(file);
			ok = move_tree(folder, game_folder, old);
			if (ok || move_tree(old, game_folder, NULL)) DeleteFileW(marker);
		}
	}
	release_lock();
	if (ok) {
		net_log("NetPoP %s was installed", new_version);
		if (open_new_version()) quit(0);
	} else {
		net_log("Could not install NetPoP %s", new_version);
	}
	SDL_AtomicSet(&state, ok ? STATE_NONE : STATE_ONLY_NOTICE);
}

const char* net_update_get_text(void) {
	static char text[80];
	text[0] = '\0';
	if (!net_update_enabled) return text;
	switch (SDL_AtomicGet(&state)) {
		case STATE_DOWNLOADING:
			snprintf(text, sizeof(text), "DOWNLOADING NetPoP %s: %d%%", new_version, SDL_AtomicGet(&percent));
			break;
		case STATE_READY:
			snprintf(text, sizeof(text), "INSTALLING NetPoP %s", new_version);
			break;
		case STATE_ONLY_NOTICE:
			snprintf(text, sizeof(text), "NetPoP %s IS AVAILABLE", new_version);
			break;
		default:
			break;
	}
	return text;
}

#endif
