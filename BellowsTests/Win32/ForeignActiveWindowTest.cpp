// Windows only: glfwPollEvents must not read another program's window as one of its own.
//
// After each frame's messages, GLFW asks Windows for the active window and reads its "GLFW"
// property as a pointer to its own window data. When two programs' input is linked (window
// switching by automation, or a window owned across programs links them), the active window can
// belong to the other program, whose pointer means nothing here. Bellows 0.10.0 crashed that way
// with two copies of an exported game open (Petit Mayor, Dec 17, 2026).
//
// This program runs itself a second time as a helper that opens a plain window whose "GLFW"
// property holds a pointer no program could use. It links its input with the helper's, makes the
// helper's window the active one, and polls GLFW's events. Before the fix this crashes reading
// that pointer; with it, the foreign window is skipped.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <GLFW/glfw3.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

	constexpr wchar_t c_HelperArgument[] = L"--foreign-window";
	// Low enough that no program has memory there, so reading through it always fails.
	constexpr ULONG_PTR c_UnusablePointer = 8;

	int Fail(const char* message)
	{
		std::fprintf(stderr, "WIN32 WINDOW TESTS FAILED: %s (error %lu)\n", message, GetLastError());
		return 1;
	}

	// The helper: a plain window with a "GLFW" property, made active when the test asks.
	int RunHelper()
	{
		WNDCLASSEXW windowClass = {};
		windowClass.cbSize = sizeof(windowClass);
		windowClass.lpfnWndProc = DefWindowProcW;
		windowClass.hInstance = GetModuleHandleW(nullptr);
		windowClass.lpszClassName = L"BellowsForeignWindow";
		if (!RegisterClassExW(&windowClass))
			return 2;

		HWND window = CreateWindowExW(0, windowClass.lpszClassName, L"Foreign window", WS_OVERLAPPEDWINDOW,
			100, 100, 320, 240, nullptr, nullptr, windowClass.hInstance, nullptr);
		if (!window || !SetPropW(window, L"GLFW", reinterpret_cast<HANDLE>(c_UnusablePointer)))
			return 3;
		ShowWindow(window, SW_SHOWNOACTIVATE);

		// Tell the test which window and thread to link with, then wait for its go-ahead.
		std::printf("%llu %lu\n", static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(window)), GetCurrentThreadId());
		std::fflush(stdout);
		char line[16] = {};
		if (!std::fgets(line, sizeof(line), stdin))
			return 4;

		// The input queues are linked now, so this window becomes the active one for both programs.
		SetActiveWindow(window);
		std::printf("active\n");
		std::fflush(stdout);

		// Keep the window alive and answering until the test closes our input.
		for (;;)
		{
			MSG message;
			while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
				DispatchMessageW(&message);
			DWORD available = 0;
			if (!PeekNamedPipe(GetStdHandle(STD_INPUT_HANDLE), nullptr, 0, nullptr, &available, nullptr))
				break;
			Sleep(10);
		}
		DestroyWindow(window);
		return 0;
	}

	bool ReadLine(HANDLE pipe, std::string& line)
	{
		line.clear();
		char character = 0;
		DWORD read = 0;
		while (ReadFile(pipe, &character, 1, &read, nullptr) && read == 1)
		{
			if (character == '\n')
				return true;
			if (character != '\r')
				line += character;
		}
		return false;
	}

	int RunTest()
	{
		SECURITY_ATTRIBUTES inherit = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		HANDLE helperOutputRead = nullptr, helperOutputWrite = nullptr;
		HANDLE helperInputRead = nullptr, helperInputWrite = nullptr;
		if (!CreatePipe(&helperOutputRead, &helperOutputWrite, &inherit, 0) || !CreatePipe(&helperInputRead, &helperInputWrite, &inherit, 0))
			return Fail("couldn't make the pipes to the helper");
		SetHandleInformation(helperOutputRead, HANDLE_FLAG_INHERIT, 0);
		SetHandleInformation(helperInputWrite, HANDLE_FLAG_INHERIT, 0);

		wchar_t program[MAX_PATH] = {};
		GetModuleFileNameW(nullptr, program, MAX_PATH);
		std::wstring commandLine = L"\"" + std::wstring(program) + L"\" " + c_HelperArgument;

		STARTUPINFOW startup = {};
		startup.cb = sizeof(startup);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdInput = helperInputRead;
		startup.hStdOutput = helperOutputWrite;
		startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
		PROCESS_INFORMATION helper = {};
		if (!CreateProcessW(program, commandLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &helper))
			return Fail("couldn't start the helper");
		CloseHandle(helperInputRead);
		CloseHandle(helperOutputWrite);

		std::string line;
		if (!ReadLine(helperOutputRead, line))
			return Fail("the helper didn't open its window");
		unsigned long long windowValue = 0;
		unsigned long threadId = 0;
		if (std::sscanf(line.c_str(), "%llu %lu", &windowValue, &threadId) != 2)
			return Fail("the helper's answer couldn't be read");
		const HWND foreignWindow = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(windowValue));

		// GLFW makes this thread's message queue, then the two queues are linked.
		if (!glfwInit())
			return Fail("GLFW couldn't start");
		if (!AttachThreadInput(GetCurrentThreadId(), threadId, TRUE))
			return Fail("couldn't link input with the helper");

		DWORD written = 0;
		WriteFile(helperInputWrite, "go\n", 3, &written, nullptr);
		if (!ReadLine(helperOutputRead, line) || line != "active")
			return Fail("the helper didn't make its window active");

		if (GetActiveWindow() != foreignWindow)
			return Fail("the helper's window isn't the active one, so the case can't be tested here");

		// The case itself: GLFW sees another program's window as the active one.
		for (int frame = 0; frame < 5; ++frame)
		{
			glfwPollEvents();
			Sleep(10);
		}

		AttachThreadInput(GetCurrentThreadId(), threadId, FALSE);
		glfwTerminate();
		CloseHandle(helperInputWrite);
		WaitForSingleObject(helper.hProcess, 10000);
		CloseHandle(helper.hProcess);
		CloseHandle(helper.hThread);
		CloseHandle(helperOutputRead);

		std::printf("WIN32 WINDOW TESTS PASSED\n");
		return 0;
	}

}

int wmain(int argc, wchar_t** argv)
{
	if (argc > 1 && std::wstring(argv[1]) == c_HelperArgument)
		return RunHelper();
	return RunTest();
}
