#include "Contexts/Game/SunPosition.h"

#include <cmath>

glm::vec3 SunPosition::DirectionAt(float hour, float latitudeDegrees, float dayOfYear, float northDegrees)
{
    constexpr float kTiltDegrees = 23.44f;
    constexpr float kDaysInYear = 365.0f;
    float declination = glm::radians(-kTiltDegrees) * std::cos(glm::radians(360.0f) * (dayOfYear + 10.0f) / kDaysInYear);
    float hourAngle = glm::radians(15.0f * (hour - 12.0f));
    float latitude = glm::radians(latitudeDegrees);

    // In the frame of the ground: east, north, up.
    float up = std::sin(latitude) * std::sin(declination) +
               std::cos(latitude) * std::cos(declination) * std::cos(hourAngle);
    float east = -std::cos(declination) * std::sin(hourAngle);
    float north = std::cos(latitude) * std::sin(declination) -
                  std::sin(latitude) * std::cos(declination) * std::cos(hourAngle);

    float turn = glm::radians(northDegrees);
    glm::vec3 northDirection(std::sin(turn), 0.0f, -std::cos(turn));
    glm::vec3 eastDirection(std::cos(turn), 0.0f, std::sin(turn));
    return glm::normalize(east * eastDirection + north * northDirection + glm::vec3(0.0f, up, 0.0f));
}
