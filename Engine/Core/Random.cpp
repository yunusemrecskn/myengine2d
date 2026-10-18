#include "Core/Random.h"
#include "Core/SessionScope.h"
#include <memory>

namespace Random {

namespace detail {
std::mt19937& engine() {
    // Varsayılan olarak rastgele tohumlanır; Random::seed(n) ile sabitlenebilir.
    static std::mt19937 gen{std::random_device{}()};
    return gen;
}
}  // namespace detail

void reseed() { detail::engine().seed(std::random_device{}()); }

SessionScope beginSession() {
    auto saved = std::make_shared<std::mt19937>(detail::engine());
    reseed();
    return SessionScope([saved] { detail::engine() = *saved; });
}

}  // namespace Random
