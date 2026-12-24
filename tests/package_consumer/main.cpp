#include <moli/engine/engine.hpp>

int main() {
    moli::engine::Payload payload = moli::engine::Payload::object();
    payload["consumer"] = true;
    return payload.at("consumer").get<bool>() ? 0 : 1;
}
