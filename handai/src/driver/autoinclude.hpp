#pragma once
// Using `malloc` or `printf` without its #include adds the header for you, with a warning.
// The list of headers lives in lib/core/auto.hn, not here. Only kicks in for undeclared names.
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../module/load.hpp"

namespace hn {

struct AutoAdded {
    Loc at;               // first use in the file
    std::string name;     // what was used
    std::string header;   // `<stdlib.h>`
};

class AutoIncludes {
public:
    explicit AutoIncludes(std::vector<std::string> flags) : flags_(std::move(flags)) {}

    // For the names `missing` (sema's Program::missing), finds the header that declares each and adds it to `extra`
    // for the file that used it, and to `added` (one entry per file and header). True if `extra` grew.
    bool add(const std::vector<std::pair<std::string, Loc>>& missing, ExtraIncludes& extra, std::vector<AutoAdded>& added);

private:
    std::vector<std::string> flags_;
    bool listed_ = false;
    std::vector<std::string> headers_;  // `<stdio.h>`, in the order of lib/core/auto.hn
    void readList();
    bool declares(const std::string& header, const std::string& name);
    std::map<std::string, CDecls> byHeader_;
    std::optional<CDecls> all_;  // every auto header read together, once
};

}  // namespace hn
