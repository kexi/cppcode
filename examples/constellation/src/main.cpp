#include <algorithm>
#include <array>
#include <iostream>
#include <string_view>

namespace sky {
struct Star {
    std::string_view name;
    double magnitude;
};

const Star& brightest(const auto& catalog) {
    return *std::min_element(
        catalog.begin(), catalog.end(),
        [](const Star& left, const Star& right) { return left.magnitude < right.magnitude; });
}
} // namespace sky

int main() {
    constexpr std::array catalog{
        sky::Star{"Vega", 0.03},
        sky::Star{"Sirius", -1.46},
        sky::Star{"Altair", 0.77},
        sky::Star{"Canopus", -0.74},
    };

    const auto& star = sky::brightest(catalog);
    std::cout << "Brightest star: " << star.name << " (" << star.magnitude << ")\n";
}
