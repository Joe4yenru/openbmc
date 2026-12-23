#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>

namespace acme
{

/** First order model of a fan: the speed approaches Target / 255 * maxRpm
 *  exponentially with time constant tau. No D-Bus in here, so that it can be
 *  unit tested on the build host. */
class FanModel
{
  public:
    static constexpr uint64_t maxTarget = 255;
    static constexpr double maxRpm = 12000.0;
    static constexpr std::chrono::duration<double> tau{2.0};

    /** @return false, leaving the target unchanged, if out of range */
    bool setTarget(uint64_t value)
    {
        if (value > maxTarget)
        {
            return false;
        }
        pwm = value;
        return true;
    }

    void setFault(bool value)
    {
        faulty = value;
        if (faulty)
        {
            speed = 0.0;
        }
    }

    void advance(std::chrono::duration<double> dt)
    {
        if (faulty || dt.count() <= 0.0)
        {
            return;
        }
        const double goal = targetRpm();
        speed += (goal - speed) * (1.0 - std::exp(-dt / tau));
        // Settle, so that a fan at constant speed stops emitting signals.
        if (std::abs(goal - speed) < 1.0)
        {
            speed = goal;
        }
    }

    uint64_t target() const
    {
        return pwm;
    }

    double targetRpm() const
    {
        return static_cast<double>(pwm) / maxTarget * maxRpm;
    }

    double rpm() const
    {
        return speed;
    }

    bool fault() const
    {
        return faulty;
    }

  private:
    // Full speed until someone takes control: too loud is safer than too hot.
    uint64_t pwm = maxTarget;
    double speed = 0.0;
    bool faulty = false;
};

} // namespace acme
