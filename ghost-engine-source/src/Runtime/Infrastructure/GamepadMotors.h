#pragma once

// The two motors of the pad that is played with, reached through XInput: an
// Xbox pad's, and any other's Steam stands in for. Elsewhere, and for a pad
// reached any other way, nothing turns.
//
// MAIN THREAD ONLY.
namespace GamepadMotors
{
    // The low, heavy motor and the high, light one, 0 to 1, held until the
    // next call. The pad is told only of a change it can be felt by.
    void Turn(float low, float high);
}
