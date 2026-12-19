// Types in an order C accepts. Only a type that comes before one it holds moves.
#include <sstream>

#include "load_impl.hpp"

namespace hn {

namespace {

// Files that use each other can leave a type before one it holds. Only such a type moves: C order is kept for the
// rest (a program that C accepts already has none).
class TypeOrder {
public:
    explicit TypeOrder(std::vector<StmtP>& types) : types_(types), state_(types.size(), 0) {
        for (size_t i = 0; i < types_.size(); i++) {
            const Stmt& s = *types_[i];
            if (s.k == SK::Typedef) typedefs_.emplace(s.name, i);
            else if ((s.k == SK::Struct && !s.isFwd) || s.k == SK::Enum)
                bodies_.emplace((s.k == SK::Enum ? "enum " : s.isUnion ? "union " : "struct ") + s.name, i);
        }
    }

    std::vector<StmtP> run() {
        for (size_t i = 0; i < types_.size(); i++) place(i);
        std::vector<StmtP> out;
        for (size_t i : order_) out.push_back(std::move(types_[i]));
        return out;
    }

private:
    std::vector<StmtP>& types_;
    std::map<std::string, size_t> typedefs_, bodies_;
    std::vector<int> state_;  // 0 not seen, 1 being placed (a cycle: C will say), 2 placed
    std::vector<size_t> order_;

    void place(size_t i) {
        if (state_[i]) return;
        state_[i] = 1;
        const Stmt& s = *types_[i];
        if (s.k == SK::Typedef) need(s.type, false);
        if (s.k == SK::Struct) members(s);
        state_[i] = 2;
        order_.push_back(i);
    }

    void members(const Stmt& s) {
        for (const StmtP& m : s.stmts) {
            if (m->anon) members(*m->anon);
            else if (m->k == SK::Decl) need(m->type, true);
        }
    }

    // `whole`: the value itself is held, so its body must come first; a pointer needs only the typedef name.
    void need(const Type& t, bool whole) {
        if (t.k == TK::Array && !t.spelled) return need(*t.elem, whole);
        std::string c = t.c, key, word;
        while (!c.empty() && c.back() == '*') { c.pop_back(); whole = false; }
        std::istringstream in(c);
        while (in >> word) {
            if (word == "const" || word == "volatile") continue;
            if (key == "struct" || key == "union" || key == "enum") {
                const auto it = bodies_.find(key + " " + word);
                if (whole && it != bodies_.end()) place(it->second);
                return;
            }
            key = word;
        }
        const auto it = typedefs_.find(key);
        if (it == typedefs_.end()) return;
        place(it->second);
        if (whole) need(types_[it->second]->type, true);
    }
};


}  // namespace

std::vector<StmtP> orderTypes(std::vector<StmtP>& types) { return TypeOrder(types).run(); }

}  // namespace hn
