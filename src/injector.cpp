// Minimal LoadLibraryW injector: CreateRemoteThread -> LoadLibraryW(path).
//
// Usage: injector.exe [process_name] [dll_path] [wait_seconds]
// Defaults: cs2.exe, cs2_esp.dll next to this exe, wait 0 (process must already be running).
//
// Needs CS2 launched with -allow_third_party_software (Trusted Mode otherwise
// blocks all foreign-code injection, regardless of how this tool is written).
#include <Windows.h>
#include <TlHelp32.h>
#include <cstdio>
#include <string>

static bool IsElevated()
{
	HANDLE token = nullptr;
	if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
	TOKEN_ELEVATION elevation{};
	DWORD size = sizeof(elevation);
	bool elevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)
		&& elevation.TokenIsElevated;
	CloseHandle(token);
	return elevated;
}

static DWORD FindProcessId(const wchar_t* name)
{
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snap == INVALID_HANDLE_VALUE) return 0;

	PROCESSENTRY32W pe{};
	pe.dwSize = sizeof(pe);
	DWORD pid = 0;
	if (Process32FirstW(snap, &pe))
	{
		do
		{
			if (_wcsicmp(pe.szExeFile, name) == 0) { pid = pe.th32ProcessID; break; }
		} while (Process32NextW(snap, &pe));
	}
	CloseHandle(snap);
	return pid;
}

static std::wstring DefaultDllPath()
{
	wchar_t exe[MAX_PATH]{};
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	std::wstring dir(exe);
	dir.resize(dir.find_last_of(L"\\/") + 1);
	return dir + L"cs2_esp.dll";
}

// Explains the handful of errors actually seen in practice, instead of just
// printing a number.
static void ExplainError(const wchar_t* step, DWORD err)
{
	wprintf(L"%s failed: error %lu", step, err);
	switch (err)
	{
	case ERROR_ACCESS_DENIED:
		wprintf(L" (ACCESS_DENIED). Either this injector is not elevated, or the game "
		        L"was launched without -allow_third_party_software and its Trusted Mode "
		        L"is blocking the injection. This is not something the injector's code "
		        L"can get around.\n");
		break;
	case ERROR_INVALID_HANDLE:
		wprintf(L" (INVALID_HANDLE). The target process likely exited between the scan and this call.\n");
		break;
	case ERROR_NOT_ENOUGH_MEMORY:
		wprintf(L" (NOT_ENOUGH_MEMORY).\n");
		break;
	default:
		wprintf(L".\n");
		break;
	}
}

int wmain(int argc, wchar_t** argv)
{
	const wchar_t* procName = argc > 1 ? argv[1] : L"cs2.exe";
	std::wstring dllArg = argc > 2 ? argv[2] : DefaultDllPath();
	const int waitSeconds = argc > 3 ? _wtoi(argv[3]) : 0;

	if (!IsElevated())
		wprintf(L"Warning: not running elevated. If OpenProcess fails with ACCESS_DENIED, "
		        L"re-run this injector as administrator.\n");

	wchar_t full[MAX_PATH]{};
	if (!GetFullPathNameW(dllArg.c_str(), MAX_PATH, full, nullptr) ||
	    GetFileAttributesW(full) == INVALID_FILE_ATTRIBUTES)
	{
		wprintf(L"DLL not found: %s\n", dllArg.c_str());
		return 1;
	}

	DWORD pid = FindProcessId(procName);
	if (!pid && waitSeconds > 0)
	{
		wprintf(L"%s not running yet, waiting up to %d seconds...\n", procName, waitSeconds);
		for (int waited = 0; waited < waitSeconds && !pid; ++waited)
		{
			Sleep(1000);
			pid = FindProcessId(procName);
		}
	}
	if (!pid)
	{
		wprintf(L"Process not running: %s\n", procName);
		return 1;
	}

	HANDLE proc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
	                          PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
	                          FALSE, pid);
	if (!proc)
	{
		ExplainError(L"OpenProcess", GetLastError());
		return 1;
	}

	BOOL wow64 = FALSE;
	IsWow64Process(proc, &wow64);
	if (wow64)
	{
		wprintf(L"Target is 32-bit; this injector and the DLL are built for x64.\n");
		CloseHandle(proc);
		return 1;
	}

	const SIZE_T bytes = (wcslen(full) + 1) * sizeof(wchar_t);
	void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	if (!remote)
	{
		ExplainError(L"VirtualAllocEx", GetLastError());
		CloseHandle(proc);
		return 1;
	}
	if (!WriteProcessMemory(proc, remote, full, bytes, nullptr))
	{
		ExplainError(L"WriteProcessMemory", GetLastError());
		VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
		CloseHandle(proc);
		return 1;
	}

	auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
		GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));

	HANDLE thread = CreateRemoteThread(proc, nullptr, 0, loadLibrary, remote, 0, nullptr);
	if (!thread)
	{
		ExplainError(L"CreateRemoteThread", GetLastError());
		VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
		CloseHandle(proc);
		return 1;
	}

	DWORD waitResult = WaitForSingleObject(thread, 10000);
	DWORD result = 0;
	GetExitCodeThread(thread, &result);   // low 32 bits of the HMODULE; 0 means LoadLibrary failed in the target

	CloseHandle(thread);
	VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
	CloseHandle(proc);

	if (waitResult == WAIT_TIMEOUT)
	{
		wprintf(L"Remote thread did not finish within 10 seconds; the target may be deadlocked or the DLL's "
		        L"entry point is blocking on something.\n");
		return 1;
	}
	if (!result)
	{
		wprintf(L"LoadLibrary returned 0 inside the target. Common causes: the DLL path is wrong for "
		        L"that process, a dependency is missing (MinHook/ImGui are statically linked so this is "
		        L"unlikely), or Trusted Mode silently voided the call. Check DebugView for [cs2-esp] output; "
		        L"if there is none at all, this did not actually run.\n");
		return 1;
	}
	wprintf(L"Injected %s into %s (pid %lu).\n", full, procName, pid);
	return 0;
}
