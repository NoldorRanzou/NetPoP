/*
NetPoP: automatic updates.
This file is part of NetPoP, based on SDLPoP (GPL v3 or later).

The new version is the latest release of the repository on GitHub. It must have the tag "v<version>" and
the file "NetPoP-<version>-win64.zip", as made by tools/make_release.sh. A folder without NetPoP.exe uses
"NetPoP-Server-<version>-win64.zip" instead. The connection is encrypted, and the
file is only used if it has the SHA-256 that GitHub gives for it.

On Linux they are "NetPoP-<version>-linux-x86_64.tar.gz" and "NetPoP-Server-<version>-linux-x86_64.tar.gz", and the
programs curl (or wget), tar and sha256sum do the work.

Everything happens in the folder "netpop-update", next to the program:
	package.*    what is downloaded
	new          its files
	old          the files that were replaced. Windows allows moving a program that is running, but not deleting it:
	             the next start deletes them.
	kept         like "old", but they may be in use for months: the first process of a dedicated server is never
	             replaced, only the one that has the room. Linux doesn't need this
	installing   it only exists while the files are being replaced. If it is still there at the start, something
	             interrupted it, and the old files are put back.
*/
#include "../common.h"
#include "net.h"
#include "net_cli.h"
#include "net_game.h"
#include "net_update.h"

byte net_update_enabled = 1;

#if ! defined _WIN32 && ! (defined __linux__ && defined __x86_64__)

void net_update_start(void) {}
void net_update_setting_changed(void) {}
void net_update_tick(void) {}
void net_update_supervise_server(void) {}
void net_update_server_tick(void) {}
void net_update_turn_on(bool on) {
	net_update_enabled = net_config.updates = on;
	net_game_save_updates();
}
const char* net_update_get_text(void) { return ""; }

#else

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>

typedef wchar_t path_char;
#define WIDE(text) L##text
#define T(text) WIDE(text)
#define SYSTEM_NAME "win64"
#define PACKAGE_TYPE ".zip"
#define PACKAGE_FILE "package.zip"
#define GAME_PROGRAM "NetPoP.exe"
#define SERVER_PROGRAM "NetPoP-Server.exe"
#define WORKER_VARIABLE L"NETPOP_SERVER_WORKER"
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

typedef char path_char;
#define T(text) text
#define SYSTEM_NAME "linux-x86_64"
#define PACKAGE_TYPE ".tar.gz"
#define PACKAGE_FILE "package.tar.gz"
#define GAME_PROGRAM "NetPoP"
#define SERVER_PROGRAM "NetPoP-Server"
#endif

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
#ifdef NETPOP_UPDATE_TEST
#define SERVER_INTERVAL_MS 8000
#define SERVER_EMPTY_MS 3000
#else
#define SERVER_INTERVAL_MS (6 * 60 * 60 * 1000) // how often a dedicated server looks for a new version
#define SERVER_EMPTY_MS 30000 // whoever has lost the connection may be coming back
#endif
#define WORKER_UPDATED 75 // exit code of the process with the room: open the new version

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
static path_char game_folder[PATH_SIZE]; // with a slash at the end
static path_char work_folder[PATH_SIZE];
static bool saved_choice = true;
static bool is_worker = false; // the process of a dedicated server that has the room
static Uint32 check_time;

static bool is_source_folder(void);

#ifdef _WIN32
// ---- Windows: files ----

static HANDLE lock = INVALID_HANDLE_VALUE; // so that two games of the same folder don't update at the same time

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

static bool delete_file(const wchar_t* path) {
	return DeleteFileW(path);
}

static bool make_file(const wchar_t* path) {
	HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	if (file == INVALID_HANDLE_VALUE) return false;
	CloseHandle(file);
	return true;
}

static bool to_path(wchar_t* path, int size, const char* text) {
	return MultiByteToWideChar(CP_UTF8, 0, text, -1, path, size) > 0;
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

static bool find_folders(void) {
	DWORD length = GetModuleFileNameW(NULL, game_folder, PATH_SIZE);
	if (length == 0 || length >= PATH_SIZE) return false;
	wchar_t* end = wcsrchr(game_folder, L'\\');
	if (end == NULL) return false;
	end[1] = L'\0';
	return join_path(work_folder, game_folder, L"netpop-update");
}

// ---- Windows: download ----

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

static bool download_info(const char* url, char* text) {
	info_type info = {.text = text};
	return http_get(url, receive_info, &info);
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

// ---- Windows: opening the program again ----

// Opens the new version with the same options. If the player has already been in the room of the options, it doesn't go back.
static bool open_new_version(void) {
	if (is_worker) return true; // it is done by the first process, see net_update_supervise_server()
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

static HANDLE worker = NULL; // only in the first process of a dedicated server

// Ctrl+C and closing the window are for both processes: the one with the room closes it, and this one waits.
static BOOL WINAPI on_console_event(DWORD event) {
	if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT && worker != NULL) WaitForSingleObject(worker, 5000);
	return TRUE;
}

void net_update_supervise_server(void) {
	wchar_t value[4], program[PATH_SIZE];
	if (GetEnvironmentVariableW(WORKER_VARIABLE, value, COUNT(value)) > 0) {
		is_worker = true;
		SetEnvironmentVariableW(WORKER_VARIABLE, NULL);
		return;
	}
	DWORD length = GetModuleFileNameW(NULL, program, PATH_SIZE);
	if (length == 0 || length >= PATH_SIZE || !find_folders() || is_source_folder()) return;
	// If this process is closed in any way, Windows closes the other one too.
	HANDLE job = CreateJobObjectW(NULL, NULL);
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE};
	if (job == NULL || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return;
	SetConsoleCtrlHandler(on_console_event, TRUE);

	STARTUPINFOW startup = {.cb = sizeof(startup)};
	startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
	startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
	startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
	HANDLE handles[] = {startup.hStdInput, startup.hStdOutput, startup.hStdError};
	for (int i = 0; i < COUNT(handles); ++i) {
		if (handles[i] == NULL || handles[i] == INVALID_HANDLE_VALUE) continue;
		SetHandleInformation(handles[i], HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
		startup.dwFlags = STARTF_USESTDHANDLES;
	}
	bool has_run = false;
	DWORD code = WORKER_UPDATED;
	while (code == WORKER_UPDATED) {
		PROCESS_INFORMATION process;
		wchar_t* command = _wcsdup(GetCommandLineW());
		SetEnvironmentVariableW(WORKER_VARIABLE, L"1");
		bool ok = command != NULL && CreateProcessW(program, command, NULL, NULL, TRUE, CREATE_SUSPENDED, NULL, NULL, &startup, &process);
		SetEnvironmentVariableW(WORKER_VARIABLE, NULL);
		free(command);
		if (!ok) {
			if (has_run) exit(1);
			SetConsoleCtrlHandler(on_console_event, FALSE);
			CloseHandle(job);
			return; // a server without updates is better than nothing
		}
		has_run = true;
		worker = process.hProcess;
		AssignProcessToJobObject(job, worker);
		ResumeThread(process.hThread);
		CloseHandle(process.hThread);
		WaitForSingleObject(worker, INFINITE);
		if (!GetExitCodeProcess(worker, &code)) code = 1;
		HANDLE closed = worker;
		worker = NULL;
		CloseHandle(closed);
	}
	exit((int)code);
}

#else
// ---- Linux: files ----

static int lock = -1; // so that two games of the same folder don't update at the same time
static char program_path[PATH_SIZE]; // of this program, before the update moves it

static bool join_path(char* path, const char* folder, const char* name) {
	size_t a = strlen(folder), b = strlen(name);
	if (a + b + 2 > PATH_SIZE) return false;
	memmove(path, folder, a);
	if (a > 0 && path[a - 1] != '/') path[a++] = '/';
	memcpy(path + a, name, b + 1);
	return true;
}

static bool path_exists(const char* path) {
	struct stat info;
	return lstat(path, &info) == 0;
}

static bool make_folder(const char* path) {
	return mkdir(path, 0755) == 0 || errno == EEXIST;
}

static bool is_dots(const char* name) {
	return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

static bool is_folder(const char* path) { // a link is not a folder
	struct stat info;
	return lstat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

static bool delete_file(const char* path) {
	return unlink(path) == 0;
}

static bool make_file(const char* path) {
	int file = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (file < 0) return false;
	close(file);
	return true;
}

static bool to_path(char* path, int size, const char* text) {
	return snprintf(path, size, "%s", text) < size;
}

// Links are deleted, but not what they point to.
static bool delete_tree(const char* folder) {
	char path[PATH_SIZE];
	bool ok = true;
	if (!path_exists(folder)) return true;
	DIR* search = opendir(folder);
	if (search != NULL) {
		struct dirent* found;
		while ((found = readdir(search)) != NULL) {
			if (is_dots(found->d_name)) continue;
			if (!join_path(path, folder, found->d_name)) ok = false;
			else ok = (is_folder(path) ? delete_tree(path) : delete_file(path)) && ok;
		}
		closedir(search);
	}
	return rmdir(folder) == 0 && ok;
}

// Moves every file of a folder to another one. The files that were there go to "backup", if it isn't NULL.
static bool move_tree(const char* from, const char* to, const char* backup) {
	char source[PATH_SIZE], target[PATH_SIZE], saved[PATH_SIZE] = "";
	if (!make_folder(to) || (backup != NULL && !make_folder(backup))) return false;
	DIR* search = opendir(from);
	if (search == NULL) return false;
	bool ok = true;
	struct dirent* found;
	while (ok && (found = readdir(search)) != NULL) {
		if (is_dots(found->d_name)) continue;
		ok = join_path(source, from, found->d_name) && join_path(target, to, found->d_name)
			&& (backup == NULL || join_path(saved, backup, found->d_name));
		if (!ok) break;
		if (is_folder(source)) {
			ok = move_tree(source, target, backup != NULL ? saved : NULL);
		} else {
			// The player may have changed this one, and the options that it doesn't have use their default value.
			if (backup != NULL && strcmp(found->d_name, "NetPoP.ini") == 0 && path_exists(target)) continue;
			if (backup != NULL && path_exists(target)) ok = rename(target, saved) == 0;
			ok = ok && rename(source, target) == 0;
		}
	}
	closedir(search);
	return ok;
}

static bool take_lock(void) {
	char path[PATH_SIZE];
	if (!join_path(path, game_folder, "netpop-update.lock")) return false;
	lock = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	if (lock < 0) return false; // for example, the folder belongs to another user
	if (flock(lock, LOCK_EX | LOCK_NB) == 0) return true;
	close(lock);
	lock = -1;
	return false;
}

static void release_lock(void) {
	if (lock >= 0) close(lock);
	lock = -1;
}

static bool find_folders(void) {
	ssize_t length = readlink("/proc/self/exe", program_path, PATH_SIZE - 1);
	if (length <= 0 || length >= PATH_SIZE - 1) return false;
	program_path[length] = '\0';
	memcpy(game_folder, program_path, length + 1);
	char* end = strrchr(game_folder, '/');
	if (end == NULL) return false;
	end[1] = '\0';
	return join_path(work_folder, game_folder, "netpop-update");
}

// ---- Linux: download ----

// Runs a program of the system and waits. What it writes goes to the file "output", or nowhere if it is NULL.
// While it works, "partial" is the file that shows the progress, or NULL.
static bool run(char* const arguments[], const char* output, const char* partial, size_t size) {
	int file = open(output != NULL ? output : "/dev/null", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	int nothing = open("/dev/null", O_RDWR | O_CLOEXEC);
	pid_t process = file >= 0 && nothing >= 0 ? fork() : -1;
	if (process == 0) {
		// Between fork() and exec, only functions that are safe with threads.
		dup2(nothing, 0); // the console of the server is not for it
		dup2(file, 1);
		dup2(nothing, 2);
		signal(SIGINT, SIG_IGN);
		execvp(arguments[0], arguments);
		_exit(127);
	}
	if (file >= 0) close(file);
	if (nothing >= 0) close(nothing);
	if (process < 0) return false;
	int result = 0;
	pid_t ended;
	while ((ended = waitpid(process, &result, WNOHANG)) == 0 || (ended < 0 && errno == EINTR)) {
		struct stat info;
		if (partial != NULL && stat(partial, &info) == 0) {
			SDL_AtomicSet(&percent, (int)MIN(info.st_size * 100 / (off_t)size, 100));
			if ((size_t)info.st_size > size) kill(process, SIGKILL);
		}
		if (SDL_AtomicGet(&cancelled)) kill(process, SIGKILL);
		SDL_Delay(50);
	}
	return ended == process && WIFEXITED(result) && WEXITSTATUS(result) == 0 && !SDL_AtomicGet(&cancelled);
}

static bool download(const char* url, const char* path, size_t size) {
#ifdef NETPOP_UPDATE_TEST
#define PROTOCOLS "=http"
#else
#define PROTOCOLS "=https"
#endif
	char* const curl[] = {"curl", "-fsSL", "--proto", PROTOCOLS, "--connect-timeout", "15", "--speed-time", "30",
		"--speed-limit", "100", "-A", "NetPoP/" NETPOP_VERSION, "-o", (char*)path, (char*)url, NULL};
	char* const wget[] = {"wget", "-q", "-T", "15", "-t", "2", "-U", "NetPoP/" NETPOP_VERSION, "-O", (char*)path, (char*)url, NULL};
	return run(curl, NULL, path, size) || (!SDL_AtomicGet(&cancelled) && run(wget, NULL, path, size));
}

static bool read_file(const char* path, char* text, size_t size) {
	FILE* file = fopen(path, "rb");
	if (file == NULL) return false;
	size_t length = fread(text, 1, size - 1, file);
	fclose(file);
	text[length] = '\0';
	return length > 0;
}

static bool download_info(const char* url, char* text) {
	char path[] = "/tmp/netpop-XXXXXX"; // the folder of the game may not allow writing
	int file = mkstemp(path);
	if (file < 0) return false;
	close(file);
	bool ok = download(url, path, MAX_INFO_SIZE) && read_file(path, text, MAX_INFO_SIZE + 1);
	unlink(path);
	SDL_AtomicSet(&percent, 0);
	return ok;
}

static bool download_package(const char* url, const char* path, size_t size, const char* sha256) {
	char sum_path[PATH_SIZE], sum[80] = "";
	struct stat info;
	char* const command[] = {"sha256sum", (char*)path, NULL};
	if (!join_path(sum_path, work_folder, "new/sum") || !download(url, path, size)) return false;
	bool ok = stat(path, &info) == 0 && (size_t)info.st_size == size && run(command, sum_path, NULL, 0)
		&& read_file(sum_path, sum, sizeof(sum)) && strncmp(sum + (sum[0] == '\\' ? 1 : 0), sha256, 64) == 0;
	unlink(sum_path);
	if (!ok && !SDL_AtomicGet(&cancelled)) net_log("The downloaded update is not correct: it won't be used");
	return ok;
}

static bool extract(void) {
	char package[PATH_SIZE], folder[PATH_SIZE];
	if (!join_path(package, work_folder, PACKAGE_FILE) || !join_path(folder, work_folder, "new")) return false;
	char* const command[] = {"tar", "-xzf", package, "-C", folder, NULL};
	return run(command, NULL, NULL, 0);
}

// ---- Linux: opening the program again ----

// The new version takes the place of this process, so whoever started it doesn't notice.
// It has the same options. If the player has already been in the room of the options, it doesn't go back.
static bool open_new_version(void) {
	static char text[32 * 1024];
	static char* arguments[256];
	int file = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
	ssize_t length = file >= 0 ? read(file, text, sizeof(text) - 1) : -1;
	if (file >= 0) close(file);
	int count = 0;
	for (ssize_t i = 0; i < length && count < COUNT(arguments) - 1; i += strlen(text + i) + 1) arguments[count++] = text + i;
	if (count == 0) arguments[count++] = program_path;
	if (!is_worker && net_config.started_online && !net_was_refused_by_version()) count = 1;
	arguments[count] = NULL;
	net_shutdown();
	SDL_Quit();
	for (int i = 3; i < 1024; ++i) {
		int flags = fcntl(i, F_GETFD);
		if (flags >= 0) fcntl(i, F_SETFD, flags | FD_CLOEXEC);
	}
	// The new program inherits them, if they are being ignored or blocked.
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	execv(program_path, arguments);
	fprintf(stderr, "NetPoP: could not open the new version\n");
	exit(1);
}

void net_update_supervise_server(void) {
	is_worker = true; // there is only one process
}

#endif
// ---- Everything else is the same in both systems ----

// Deletes what the last update has left. That program may still be closing.
static bool clean(void) {
	path_char marker[PATH_SIZE], old[PATH_SIZE];
	if (!join_path(marker, work_folder, T("installing")) || !join_path(old, work_folder, T("old"))) return false;
	if (path_exists(marker)) {
		net_log("The last update was interrupted: going back to the previous files");
		if (path_exists(old) && !move_tree(old, game_folder, NULL)) return false;
		delete_file(marker);
	}
	for (int i = 0; i < CLEAN_TRIES; ++i) {
		static const path_char* const names[] = {T("new"), T("old"), T(PACKAGE_FILE)};
		bool ok = true;
		for (int j = 0; j < COUNT(names); ++j) {
			path_char path[PATH_SIZE];
			if (!join_path(path, work_folder, names[j])) return false;
			if (path_exists(path) && !delete_file(path)) ok = delete_tree(path) && ok;
		}
		if (ok) {
			delete_tree(work_folder); // "kept" may still be in use
			return true;
		}
		if (SDL_AtomicGet(&cancelled)) return false;
		SDL_Delay(500);
	}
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

static bool has_only_server(void) {
	path_char path[PATH_SIZE];
	return join_path(path, game_folder, T(GAME_PROGRAM)) && !path_exists(path);
}

static void get_package_name(char* name, size_t size, const char* version) {
	snprintf(name, size, "NetPoP-%s%s-" SYSTEM_NAME, has_only_server() ? "Server-" : "", version);
}

// The package has a single folder with everything inside.
static bool get_new_folder(path_char* folder) {
	path_char path[PATH_SIZE], path_name[64];
	char name[64];
	get_package_name(name, sizeof(name), new_version);
	return to_path(path_name, COUNT(path_name), name)
		&& join_path(path, work_folder, T("new")) && join_path(folder, path, path_name)
		&& join_path(path, folder, has_only_server() ? T(SERVER_PROGRAM) : T(GAME_PROGRAM)) && path_exists(path);
}

// The folder of the source code is not touched: it would get mixed with the files of the package.
static bool is_source_folder(void) {
	path_char path[PATH_SIZE];
	return !join_path(path, game_folder, T(".git")) || path_exists(path);
}

static state_type look_for_update(void) {
	char tag[24], file_name[80], package_name[64], url[256], sha256[65];
	path_char path[PATH_SIZE];
	size_t size = 0;
	bool can_install = (!net_config.dedicated || is_worker) && !is_source_folder() && take_lock();
	if (can_install && !clean()) return STATE_NONE; // the next time

	char* info = malloc(MAX_INFO_SIZE + 1);
	if (info == NULL) return STATE_NONE;
	info[0] = '\0';
	bool found = download_info(LATEST_URL, info) && get_text(info, "tag_name", tag, sizeof(tag));
	const char* version = tag + (found && tag[0] == 'v' ? 1 : 0);
	if (!found) {
		net_log("Could not look for updates");
	} else {
		found = version[0] != '\0' && strspn(version, "0123456789.") == strlen(version) && is_newer(version, NETPOP_VERSION);
	}
	if (found) {
		get_package_name(package_name, sizeof(package_name), version);
		snprintf(file_name, sizeof(file_name), "%s" PACKAGE_TYPE, package_name);
		snprintf(url, sizeof(url), "%s/%s/%s", DOWNLOAD_URL, tag, file_name);
		snprintf(new_version, sizeof(new_version), "%s", version);
		found = find_package(info, file_name, &size, sha256);
	}
	free(info);
	if (!found) return STATE_NONE;

	net_log("NetPoP %s is available: https://github.com/" NETPOP_REPOSITORY "/releases", new_version);
	if (!can_install) return STATE_ONLY_NOTICE;
	SDL_AtomicSet(&state, STATE_DOWNLOADING);
	bool ok = make_folder(work_folder)
		&& join_path(path, work_folder, T("new")) && make_folder(path)
		&& join_path(path, work_folder, T(PACKAGE_FILE)) && download_package(url, path, size, sha256)
		&& extract() && get_new_folder(path);
	if (ok) {
		if (is_worker) net_log("NetPoP %s will be installed when nobody is in the room", new_version);
		return STATE_READY;
	}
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
	check_time = SDL_GetTicks();
	thread = SDL_CreateThread(update_thread, "update", NULL);
}

void net_update_start(void) {
	net_update_enabled = net_config.updates != 0;
	saved_choice = net_update_enabled;
	if (!find_folders()) return;
	if (net_update_enabled) start_thread();
}

void net_update_setting_changed(void) {
	if (net_update_enabled == saved_choice) return;
	saved_choice = net_update_enabled;
	net_config.updates = net_update_enabled;
	net_game_save_config();
	if (work_folder[0] == 0) return;
	if (net_update_enabled) start_thread();
	else SDL_AtomicSet(&cancelled, 1);
}

void net_update_server_tick(void) {
	static Uint32 busy_time = 0;
	if (!is_worker || !net_update_enabled || work_folder[0] == 0) return;
	Uint32 now = SDL_GetTicks();
	if (net_count_players() > 0 || net_count_spectators() > 0) busy_time = now;
	int current = SDL_AtomicGet(&state);
	if (current == STATE_READY) {
		if (now - busy_time >= SERVER_EMPTY_MS) net_update_tick();
	} else if (current != STATE_DOWNLOADING && now - check_time >= SERVER_INTERVAL_MS) {
		start_thread();
	}
}

void net_update_turn_on(bool on) {
	if (net_update_enabled == on) return;
	net_update_enabled = saved_choice = on;
	net_config.updates = on;
	if (!net_game_save_updates()) net_log("Could not write netpop.cfg: this will be forgotten when the server closes");
	if (work_folder[0] == 0) return;
	if (on) start_thread();
	else SDL_AtomicSet(&cancelled, 1);
}

void net_update_tick(void) {
	if (!net_update_enabled || SDL_AtomicGet(&state) != STATE_READY) return;
	path_char marker[PATH_SIZE], old[PATH_SIZE], folder[PATH_SIZE];
	bool ok = false;
	if (get_new_folder(folder) && join_path(old, work_folder, T("old")) && join_path(marker, work_folder, T("installing"))) {
		if (make_file(marker)) {
			ok = move_tree(folder, game_folder, old);
			if (ok || move_tree(old, game_folder, NULL)) delete_file(marker);
			if (ok && is_worker && join_path(folder, work_folder, T("kept")) && make_folder(folder)) {
				path_char kept[PATH_SIZE];
				if (join_path(kept, folder, T("") NETPOP_VERSION)) move_tree(old, kept, NULL);
			}
		}
	}
	release_lock();
	if (ok) {
		net_log("NetPoP %s was installed", new_version);
		if (open_new_version()) quit(is_worker ? WORKER_UPDATED : 0);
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
