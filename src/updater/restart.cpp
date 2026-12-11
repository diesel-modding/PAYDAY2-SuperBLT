#include "restart.h"

#include "util/util.h"

#include <cstdio>
#include <filesystem>
#include <format>
#include <string>
#include <vector>
#include <windows.h>

using namespace raidhook;

using std::filesystem::path;

// ENV vars used to pass startup info to restart command
static const wchar_t* ENV_EXE = L"SBLT_RESTART_EXE";
static const wchar_t* ENV_CMDLINE = L"SBLT_RESTART_CMDLINE";
static const wchar_t* ENV_DIR = L"SBLT_RESTART_DIR";

static std::wstring GetEnvW(const wchar_t* name)
{
	DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
	if (size == 0)
	{
		return {};
	}

	std::wstring value(size, L'\0');
	DWORD written = GetEnvironmentVariableW(name, value.data(), size);
	value.resize(written);
	return value;
}

static std::wstring GetModulePathW()
{
	std::wstring buffer(MAX_PATH, L'\0');

	while (true)
	{
		DWORD length = GetModuleFileNameW(nullptr, buffer.data(), (DWORD)buffer.size());

		if (length == 0)
			return {};

		if (length < buffer.size())
		{
			buffer.resize(length);
			return buffer;
		}

		buffer.resize(buffer.size() * 2);
	}
}

static void ClearRestartEnv()
{
	SetEnvironmentVariableW(ENV_EXE, nullptr);
	SetEnvironmentVariableW(ENV_CMDLINE, nullptr);
	SetEnvironmentVariableW(ENV_DIR, nullptr);
}

bool raidhook::QueueRestart()
{
	std::wstring exePath = GetModulePathW();
	if (exePath.empty())
	{
		std::string error = std::format("Failed to find game exe {}", GetLastError());
		RAIDHOOK_LOG_WARN("Restart: " << error);

		return false;
	}

	std::wstring exeDir = path(exePath).parent_path().wstring(); // directory of payday2 exe
	std::wstring cmdLine = GetCommandLineW(); // arguments used to launch the game initially

	std::string dllFilename = Util::GetModuleFileNameCxx(blt::THIS_COMPONENT);
	path dllPath = dllFilename;
	std::string dllDir = dllPath.parent_path().string();
	std::string dllName = dllPath.filename().string();

	std::string watcherCmd = std::format("rundll32.exe .\\{},RUNDLL_RestartWatcher {}", dllName, GetCurrentProcessId());

	// Passing these as env vars seems safer than passing them as arguments
	SetEnvironmentVariableW(ENV_EXE, exePath.c_str());
	SetEnvironmentVariableW(ENV_CMDLINE, cmdLine.c_str());
	SetEnvironmentVariableW(ENV_DIR, exeDir.c_str());

	STARTUPINFOA si;
	PROCESS_INFORMATION pi;

	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	ZeroMemory(&pi, sizeof(pi));

	// starting of restart watcher process
	bool success = CreateProcessA(
		nullptr,
		watcherCmd.data(),
		nullptr,
		nullptr,
		FALSE,
		0,
		nullptr,
		dllDir.c_str(),
		&si,
		&pi
	);

	ClearRestartEnv();

	if (!success)
	{
		std::string error = std::format("Failed to create restart process {}", GetLastError());
		RAIDHOOK_LOG_WARN("Restart: " << error);

		return false;
	}

	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);

	return true;
}

extern "C" __declspec(dllexport) void CALLBACK RUNDLL_RestartWatcher(HWND hwnd, HINSTANCE hinst, LPSTR lpszCmdLine, int nCmdShow)
{
	DWORD pid = strtoul(lpszCmdLine ? lpszCmdLine : "", nullptr, 10);

	std::wstring exePath = GetEnvW(ENV_EXE);
	std::wstring cmdLine = GetEnvW(ENV_CMDLINE);
	std::wstring exeDir = GetEnvW(ENV_DIR);

	ClearRestartEnv();

	if (pid == 0 || exePath.empty() || cmdLine.empty())
	{
		return;
	}

	HANDLE game = OpenProcess(SYNCHRONIZE, FALSE, pid);

	if (game)
	{
		// Wait for game process to exit with 30s timeout
		DWORD response = WaitForSingleObject(game, 30 * 1000);
		CloseHandle(game);

		// Checks that the process exited
		if (response != WAIT_OBJECT_0)
		{
			return;
		}
	}

	// Small delay before relaunching so steam doesn't freak out
	Sleep(2000);

	// CreateProcessW needs a mutable string
	std::vector<wchar_t> cmdBuffer(cmdLine.begin(), cmdLine.end());
	cmdBuffer.push_back(L'\0');

	STARTUPINFOW si;
	PROCESS_INFORMATION pi;

	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	ZeroMemory(&pi, sizeof(pi));

	if (!CreateProcessW(
		exePath.c_str(),
		cmdBuffer.data(),
		nullptr,
		nullptr,
		FALSE,
		0,
		nullptr,
		exeDir.empty() ? nullptr : exeDir.c_str(),
		&si,
		&pi
	))
	{
		DWORD error = GetLastError();
		std::string dialogMessage = std::format("SuperBLT failed to restart {}\nPlease restart manually", error);
		MessageBoxA(nullptr, dialogMessage.c_str(), "SuperBLT", MB_OK | MB_ICONWARNING);

		return;
	}

	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
}
