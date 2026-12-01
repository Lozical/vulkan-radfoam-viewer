#pragma once

#include <chrono>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/glm.hpp>

namespace bonsai
{
inline constexpr float orbitRadius = 2.70f;
inline constexpr float orbitDurationSeconds = 12.0f;
inline constexpr float referenceFocalLength = 805.67529296875f;
inline constexpr float referenceWidth = 780.0f;

inline float orbitAngle(std::chrono::steady_clock::duration elapsed)
{
    const float seconds = std::chrono::duration<float>(elapsed).count();
    return 6.2831853f * std::fmod(seconds, orbitDurationSeconds) / orbitDurationSeconds;
}

inline void orbitCamera(float angle, float pitch, float radius,
                        glm::vec3& position, glm::mat3x4& rotation)
{
    // Fit in scene coordinates from RadFoam-Bonsai-lower.webm.
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    const glm::vec3 center(0.44918f, 1.194998f, 1.07048f);
    const glm::vec3 fittedPosition = glm::vec3(1.04141f, -0.19166f, 0.01211f)
        + c * glm::vec3(-4.40055f, -2.14250f, 1.14782f)
        + s * glm::vec3(2.20983f, -3.11536f, 3.89784f);
    const auto right = glm::normalize(glm::vec3(0.01375f, -0.00758f, 0.01248f)
        + c * glm::vec3(-0.38433f, 0.48439f, -0.76899f)
        + s * glm::vec3(-0.89334f, -0.43634f, 0.17797f));
    const auto fittedForward = glm::vec3(-0.09168f, 0.23886f, 0.21007f)
        + c * glm::vec3(0.82652f, 0.38926f, -0.17118f)
        + s * glm::vec3(-0.37975f, 0.48567f, -0.72875f);
    const auto forward = glm::normalize(fittedForward - right * glm::dot(right, fittedForward));
    const glm::mat3 tilt(glm::rotate(glm::mat4(1.0f), pitch, right));
    const auto tiltedForward = tilt * forward;
    // Shader pixel Y increases down the screen.
    const auto down = glm::cross(tiltedForward, right);
    position = center + tilt * (fittedPosition - center) * (0.56f * radius / orbitRadius);
    rotation = glm::mat3x4(glm::vec4(right, 0), glm::vec4(down, 0), glm::vec4(tiltedForward, 0));
}
}
