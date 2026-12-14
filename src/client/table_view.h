#pragma once

#include "common/json.h"

namespace poker::client {
class Countdown {
public:
    void Update(const common::Json& view, std::int64_t now);
    int Seconds(std::int64_t now) const;
    const std::string& Key() const { return key_; }
private:
    std::string key_;
    std::int64_t deadline_ = 0;
};

std::string Render(const common::Json& view, int seconds, int width, bool color);
} // namespace poker::client
