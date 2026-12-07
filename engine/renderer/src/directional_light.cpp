#include "dd/renderer/directional_light.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <stdexcept>

namespace dd_renderer {

const std::array<float, 3>& DirectionalLight::direction() const noexcept { return direction_; }
const std::array<float, 3>& DirectionalLight::color() const noexcept { return color_; }
float DirectionalLight::intensity() const noexcept { return intensity_; }

void DirectionalLight::setDirection(std::array<float, 3> direction) {
    const glm::dvec3 vector{direction[0], direction[1], direction[2]};
    const double length = glm::length(vector);
    if (!std::isfinite(length) || length == 0.0) {
        throw std::invalid_argument("Directional light direction must be finite and nonzero");
    }
    const glm::vec3 normalized{vector / length};
    direction_ = {normalized.x, normalized.y, normalized.z};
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
