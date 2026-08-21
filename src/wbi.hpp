#pragma once

#include <map>
#include <string>

namespace bili_live {

class WbiSigner {
public:
    bool refresh(const std::map<std::string, std::string>& headers);
    std::map<std::string, std::string> sign(std::map<std::string, std::string> params) const;

private:
    std::string key_;
};

} // namespace bili_live
