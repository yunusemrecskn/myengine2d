#include "Core/Random.h"

namespace Random {

namespace detail {
std::mt19937& engine() {
    // Varsayılan olarak rastgele tohumlanır; Random::seed(n) ile sabitlenebilir.
    static std::mt19937 gen{std::random_device{}()};
    return gen;
}
}  // namespace detail

void reseed() { detail::engine().seed(std::random_device{}()); }

}  // namespace Random
