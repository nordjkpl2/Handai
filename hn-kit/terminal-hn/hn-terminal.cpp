// Handainan terminal (Windows): copy hn-terminal.exe into a project folder and double-click it.
// Opens cmd in that folder with hn, clang and cmake on PATH, the command list (`hn help`) and a coloured prompt.
// HN_BIN_DIR, HN_CC_DIR and HN_CMAKE_DIR come from CMakeLists.txt.
#include <windows.h>

#include <string>

static std::wstring env(const wchar_t* name) {
    DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    std::wstring value(n, L'\0');
    if (n) value.resize(GetEnvironmentVariableW(name, &value[0], n));
    return value;
}

// Ctrl+C belongs to the shell and to the program it runs, not to this launcher.
static BOOL WINAPI ignoreCtrl(DWORD) { return TRUE; }

int main() {
    // Current folder: a double click starts here in the exe's folder, a Windows Terminal profile in its startingDirectory.
    wchar_t cwd[MAX_PATH];
    std::wstring folder(cwd, GetCurrentDirectoryW(MAX_PATH, cwd));

    std::wstring bin = L"" HN_BIN_DIR;
    wchar_t self[MAX_PATH];
    std::wstring own(self, GetModuleFileNameW(nullptr, self, MAX_PATH));
    own.resize(own.rfind(L'\\'));
    // portable build only: elsewhere an hn.exe beside this launcher may be a project's own file
    if (bin == L".") bin = own;
    std::wstring path = bin + L";" HN_CC_DIR ";" HN_CMAKE_DIR;
    for (wchar_t& c : path)
        if (c == L'/') c = L'\\';
    SetEnvironmentVariableW(L"PATH", (path + L";" + env(L"PATH")).c_str());
    // blank line, red dot + folder, then the input line
    SetEnvironmentVariableW(L"PROMPT", L"$_$E[91m\x25CF$E[0m $E[93m$P$E[0m$_$E[90m$G$E[0m ");
    // The prompt's colours need this even if nothing else switches the console to escape sequences.
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

    // "hn Rubro" theme through the console API. Console table order: black, blue, green, cyan, red, magenta, yellow, white, then bright.
    // shortcut: Windows Terminal may not forward this table to its window; if colours stay the same there, set the scheme in its profile.
    static const COLORREF theme[16] = {
        RGB(0x14, 0x0A, 0x0B), RGB(0xB0, 0x47, 0x5A), RGB(0xC9, 0xA2, 0x7E), RGB(0xF2, 0x8C, 0x8C),
        RGB(0xD7, 0x26, 0x3D), RGB(0xC2, 0x18, 0x5B), RGB(0xFF, 0x8A, 0x5B), RGB(0xE8, 0xD6, 0xD6),
        RGB(0x6E, 0x55, 0x57), RGB(0xD6, 0x5F, 0x73), RGB(0xE5, 0xC3, 0xA0), RGB(0xFF, 0xB3, 0xB3),
        RGB(0xFF, 0x4D, 0x4D), RGB(0xFF, 0x5C, 0x8A), RGB(0xFF, 0xB3, 0x8A), RGB(0xFF, 0xF0, 0xF0)};
    CONSOLE_SCREEN_BUFFER_INFOEX info = {};
    info.cbSize = sizeof info;
    if (GetConsoleScreenBufferInfoEx(out, &info)) {
        for (int i = 0; i < 16; ++i) info.ColorTable[i] = theme[i];
        info.wAttributes = 7;  // text: entry 7, background: entry 0
        ++info.srWindow.Right, ++info.srWindow.Bottom;  // Get returns an inclusive rectangle that Set would shrink by one
        SetConsoleScreenBufferInfoEx(out, &info);
    }

    SetConsoleOutputCP(CP_UTF8);  // programs print UTF-8 text (accents) correctly
    SetConsoleTitleW((L"hn - " + folder).c_str());
    std::wstring shell = env(L"ComSpec");
    // `hn help` is the opening text. Full path: a double click must not run an `hn` found in the project folder.
    std::wstring args = L"cmd.exe /K \"\"" + path.substr(0, path.find(L';')) + L"\\hn.exe\" help\"";
    STARTUPINFOW startup = {};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process;
    if (!CreateProcessW(shell.c_str(), &args[0], nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
        MessageBoxW(nullptr, L"could not start cmd.exe", L"hn-terminal", MB_ICONERROR);
        return 1;
    }
    SetConsoleCtrlHandler(ignoreCtrl, TRUE);
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    return int(code);
}
