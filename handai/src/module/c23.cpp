// Which of C23 the program uses where the C compiler's default standard refuses it (see usesC23).
#include "load_impl.hpp"

#include "../common/directive.hpp"

namespace hn {

// Which of C23 the program uses where the C compiler's default standard refuses it, so the driver can ask for
// C23 by itself. Words that a header turns into macros in older C only count when that header is not included.
bool usesC23(const std::vector<Source>& sources) {
    bool alignHeader = false, threadHeader = false, aligned = false, threadLocal = false, ownUnreachable = false;
    bool unreachable = false, other = false;
    for (const Source& s : sources) {
        const std::vector<Token>& t = s.tokens;
        auto text = [&](size_t i) -> const std::string& {
            static const std::string none;
            return i < t.size() ? t[i].text : none;
        };
        for (size_t i = 0; i < t.size(); i++) {
            const std::string& w = t[i].text;
            if (t[i].k == T::Directive) {
                alignHeader |= w.find("<stdalign.h>") != std::string::npos;
                threadHeader |= w.find("<threads.h>") != std::string::npos;
                ownUnreachable |= directiveWord(w) == "define" && macroName(w) == "unreachable";
            } else if (w == "(") {
                other |= text(i + 1) == "..." && text(i + 2) == ")";  // `f(...)`
            } else if (t[i].k != T::Ident) {
                continue;
            } else if (w == "va_start") {
                other |= text(i + 1) == "(" && text(i + 3) == ")";  // without the last parameter
            } else if (w == "nullptr_t") {
                other = true;
            } else if (w == "alignas" || w == "alignof") {
                aligned |= text(i + 1) == "(";
            } else if (w == "thread_local") {
                threadLocal |= i + 1 < t.size() && t[i + 1].k == T::Ident;
            } else if (w == "unreachable" && text(i + 1) == "(" && text(i + 2) == ")") {
                const std::string& before = i ? t[i - 1].text : text(t.size());
                if (i && t[i - 1].k == T::Ident && before != "return" && before != "else" && before != "do")
                    ownUnreachable = true;  // `void unreachable()`: the program has its own
                else if (before != "." && before != "->")
                    unreachable = true;
            }
        }
    }
    return other || (unreachable && !ownUnreachable) || (aligned && !alignHeader) || (threadLocal && !threadHeader);
}

}  // namespace hn
