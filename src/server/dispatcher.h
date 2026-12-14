#pragma once

#include "server/scheduler.h"

namespace poker::server {
struct Session {
    std::uint64_t id;
    std::string name;
};

class Dispatcher {
public:
    explicit Dispatcher(Scheduler& game) : game_(game) {}
    common::Json Reply(Session& peer, const common::Json& message, std::int64_t now);

private:
    common::Json Dispatch(Session& peer, const std::string& type, const std::string& id,
                          const common::Json& data, std::int64_t now);
    Scheduler& game_;
};
} // namespace poker::server
