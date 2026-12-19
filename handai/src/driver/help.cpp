#include "help.hpp"

#include <iostream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace hn {

namespace {

struct Command {
    const char* name;
    const char* what;
};

const Command kCommands[] = {
    {"hn run", "compila e roda"},
#ifdef _WIN32
    {"hn build", "gera o .exe"},
    {"hn out", "mostra o C gerado em build\\hn"},
#else
    {"hn build", "gera o executável"},
    {"hn out", "mostra o C gerado em build/hn"},
#endif
    {"hn direct", "compila com o seu comando (sem comando: CMake com as otimizações do hn por baixo das do projeto; sem .hn na pasta: só roda o comando)"},
    {"hn file.hn", "escreve o C na tela (com -o out.c: num arquivo)"},
    {"hn help", "mostra esta lista (ou hn ?)"},
    {"hn --help", "uso completo e opções"},
};

std::string commandList(bool colour) {
    const auto paint = [colour](const char* code, const std::string& text) {
        return colour ? "\x1b[" + std::string(code) + "m" + text + "\x1b[0m" : text;
    };
    std::string s = "\n  " + paint("91", "●") + " " + paint("1", "hn") + " " + paint("90", HN_VERSION) + "\n\n";
    for (const Command& c : kCommands) {
        std::string name = c.name + 3;  // the red dot stands for "hn"
        name.resize(11, ' ');
        s += "    " + paint("91", "●") + " " + paint("96", name) + c.what + "\n";
    }
    return s;
}

}  // namespace

void printCommands() {
#ifdef _WIN32
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;
    if (GetConsoleMode(out, &mode)) {  // a console: UTF-16 shows the dot and accents under any code page
        const bool colour = SetConsoleMode(out, mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        const std::string text = commandList(colour);
        std::wstring wide(text.size(), L'\0');
        wide.resize(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), &wide[0], int(wide.size())));
        DWORD written;
        WriteConsoleW(out, wide.data(), DWORD(wide.size()), &written, nullptr);
        SetConsoleMode(out, mode);
        return;
    }
    std::cout << commandList(false);
#else
    std::cout << commandList(isatty(STDOUT_FILENO));
#endif
}

}  // namespace hn
