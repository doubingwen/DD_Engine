#include "dd/renderer/directional_light.h"

#include <cmath>
#include <stdexcept>

namespace dd_renderer {

const std::array<float, 3>& DirectionalLight::direction() const noexcept { return direction_; }
const std::array<float, 3>& DirectionalLight::color() const noexcept { return color_; }
float DirectionalLight::intensity() const noexcept { return intensity_; }

void DirectionalLight::setDirection(std::array<float, 3> direction) {
    const double x = direction[0], y = direction[1], z = direction[2];
    const double length = std::sqrt(x * x + y * y + z * z);
    if (!std::isfinite(length) || length == 0.0) {
        throw std::invalid_argument("Directional light direction must be finite and nonzero");
    }
    direction_ = {static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)};
}

void DirectionalLight::setColor(std::array<float, 3> linearRgb) {
    for (const float channel : linearRgb) {
        if (!std::isfinite(channel) || channel < 0.0f) {
            throw std::invalid_argument("Directional light color must have finite, nonnegative channels");
        }
    }
    color_ = linearRgb;
}

void DirectionalLight::setIntensity(float intensity) {
    if (!std::isfinite(intensity) || intensity < 0.0f) {
        throw std::invalid_argument("Directional light intensity must be finite and nonnegative");
    }
    intensity_ = intensity;
}

} // namespace dd_renderer
