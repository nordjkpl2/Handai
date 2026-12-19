// Types of the object-like macros of a header (see macros.hpp).
#include "macros.hpp"

#include <cstdlib>
#include <cstring>

#include "tokens.hpp"

namespace hn {

namespace {

// The type of a number as C reads it. Unknown for what this reader does not follow.
Type numberType(const std::string& s) {
    const bool hex = s.size() > 1 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    const bool fp = s.find('.') != std::string::npos || (!hex && s.find_first_of("eE") != std::string::npos) ||
                    (hex && s.find_first_of("pP") != std::string::npos);
    if (fp) {
        const char last = s.back();
        return typeOfKind(last == 'f' || last == 'F' ? TK::Float : last == 'l' || last == 'L' ? TK::LDouble : TK::Double);
    }
    size_t end = s.size();
    int longs = 0;
    bool uns = false;
    if (s.size() > 3 && s.compare(s.size() - 3, 3, "i64") == 0) {  // MSVC suffixes
        longs = 2;
        end -= 3;
        uns = end && (s[end - 1] == 'u' || s[end - 1] == 'U');
    } else {
        while (end && std::strchr("uUlL", s[end - 1])) {
            if (s[end - 1] == 'u' || s[end - 1] == 'U') uns = true;
            else longs++;
            end--;
        }
    }
    if (longs >= 2) return typeOfKind(uns ? TK::ULLong : TK::LLong);
    if (longs == 1) return typeOfKind(uns ? TK::ULong : TK::Long);
    const unsigned long long v = std::strtoull(s.c_str(), nullptr, 0);
    if (v > 0xffffffffULL) return typeOfKind(uns ? TK::ULLong : TK::LLong);
    if (uns || (v > 0x7fffffffULL && s[0] == '0')) return typeOfKind(TK::UInt);
    return typeOfKind(v > 0x7fffffffULL ? TK::LLong : TK::Int);
}

class Macros {
public:
    explicit Macros(CDecls& d) : d_(d) {}
    std::map<std::string, std::string> bodies;  // of the object-like ones

    void run() {
        for (auto& [name, body] : bodies) d_.macros[name] = typeOf(name, 0);
    }

private:
    CDecls& d_;
    std::set<std::string> open_;

    Type typeOf(const std::string& name, int depth) {
        auto it = bodies.find(name);
        if (it == bodies.end() || depth > 8 || !open_.insert(name).second) return {};
        std::vector<Tok> t;
        tokenize(it->second, 0, it->second.size(), t);
        const Type r = value(t, depth);
        open_.erase(name);
        return r;
    }

    // Literals, `(T)x`, another name, and a call of a known function: enough for the constants and the
    // objects (stdin, errno) that headers write as macros.
    Type value(std::vector<Tok> t, int depth) {
        while (t.size() >= 2 && t.front().s == "(" && closes(t, 0) == t.size() - 1) {
            t.erase(t.begin());
            t.pop_back();
        }
        if (t.empty()) return {};
        if (t.size() == 2 && (t[0].s == "-" || t[0].s == "+" || t[0].s == "~")) t.erase(t.begin());
        if (t.size() == 1) {
            if (t[0].k == 'n') return numberType(t[0].s);
            if (t[0].k == 's') return t[0].s[0] == '"' ? typeOfKind(TK::Str) : t[0].s[0] == '\'' ? typeOfKind(TK::Int) : Type{};
            if (t[0].k != 'i') return {};
            auto v = d_.vars.find(t[0].s);
            if (v != d_.vars.end()) return v->second;
            if (auto f = d_.funcs.find(t[0].s); f != d_.funcs.end()) {  // `#define CreateFile CreateFileW`
                Type r;
                r.k = TK::FuncPtr;
                r.fn = f->second;
                r.c = f->second->ret.c + " (*)(...)";
                return r;
            }
            return typeOf(t[0].s, depth + 1);
        }
        if (t[0].s == "(" && t[1].s == "*" && t.size() > 3) {  // `(*_errno())`
            const Type r = value({t.begin() + 2, t.end()}, depth + 1);
            return r.elem ? *r.elem : Type{};
        }
        if (t[0].s == "*") {
            const Type r = value({t.begin() + 1, t.end()}, depth + 1);
            return r.elem ? *r.elem : Type{};
        }
        if (t[0].s == "(") {
            const size_t e = closes(t, 0);
            if (e == 0 || e + 1 >= t.size()) return {};
            auto first = d_.typedefs.find(t[1].s);
            static const std::set<std::string> words = {"void", "char", "short", "int", "long", "unsigned", "signed",
                                                        "float", "double", "const", "struct"};
            if (first == d_.typedefs.end() && !words.count(t[1].s)) return {};
            return cast(t, e);
        }
        if (t[0].k == 'i' && t[1].s == "(" && closes(t, 1) == t.size() - 1) {
            auto f = d_.funcs.find(t[0].s);
            return f == d_.funcs.end() ? Type{} : f->second->ret;
        }
        return {};
    }

    Type cast(const std::vector<Tok>& t, size_t close) {
        if (close == 2) {
            auto td = d_.typedefs.find(t[1].s);
            if (td != d_.typedefs.end()) return td->second;
        }
        auto td = d_.typedefs.find(t[1].s);
        if (td != d_.typedefs.end() && close == 3 && t[2].s == "*") {
            Type r{td->second.k == TK::Char ? TK::Str : TK::Ptr, t[1].s + "*"};
            r.elem = std::make_shared<Type>(td->second);
            return r;
        }
        std::string spelled;
        int stars = 0;
        for (size_t i = 1; i < close; i++) {
            if (t[i].s == "*") stars++;
            else if (stars) return {};
            else spelled += (spelled.empty() ? "" : " ") + t[i].s;
        }
        return typeFromC(spelled + std::string((size_t)stars, '*'));
    }

    static size_t closes(const std::vector<Tok>& t, size_t open) {
        int depth = 0;
        for (size_t i = open; i < t.size(); i++) {
            if (t[i].s == "(") depth++;
            else if (t[i].s == ")" && --depth == 0) return i;
        }
        return 0;
    }
};

}  // namespace

void typeMacros(CDecls& d, std::map<std::string, std::string> bodies) {
    Macros macros(d);
    macros.bodies = std::move(bodies);
    macros.run();
}

}  // namespace hn
