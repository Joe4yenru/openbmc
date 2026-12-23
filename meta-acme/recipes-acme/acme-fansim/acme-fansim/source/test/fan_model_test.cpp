#include "fan_model.hpp"

#include <gtest/gtest.h>

using acme::FanModel;
using namespace std::chrono_literals;

namespace
{

void run(FanModel& fan, std::chrono::milliseconds total,
         std::chrono::milliseconds step = 250ms)
{
    for (auto t = 0ms; t < total; t += step)
    {
        fan.advance(step);
    }
}

FanModel settledAt(uint64_t target)
{
    FanModel fan;
    EXPECT_TRUE(fan.setTarget(target));
    run(fan, 60s);
    return fan;
}

} // namespace

TEST(FanModel, StartsStoppedAndHeadsForFullSpeed)
{
    FanModel fan;
    EXPECT_EQ(fan.target(), 255);
    EXPECT_DOUBLE_EQ(fan.rpm(), 0.0);
    run(fan, 60s);
    EXPECT_DOUBLE_EQ(fan.rpm(), 12000.0);
}

TEST(FanModel, SettlesExactlyAtTargetRpm)
{
    EXPECT_DOUBLE_EQ(settledAt(0).rpm(), 0.0);
    EXPECT_DOUBLE_EQ(settledAt(51).rpm(), 2400.0);
    EXPECT_DOUBLE_EQ(settledAt(255).rpm(), 12000.0);
}

TEST(FanModel, RejectsTargetOutOfRange)
{
    FanModel fan;
    ASSERT_TRUE(fan.setTarget(100));
    EXPECT_FALSE(fan.setTarget(256));
    EXPECT_EQ(fan.target(), 100);
}

TEST(FanModel, Reaches63PercentAfterTwoSeconds)
{
    FanModel fan;
    run(fan, 2s);
    EXPECT_NEAR(fan.rpm(), 12000.0 * 0.632, 12.0);
}

TEST(FanModel, ResponseDoesNotDependOnTickLength)
{
    FanModel fine;
    FanModel coarse;
    run(fine, 2s, 10ms);
    run(coarse, 2s, 1000ms);
    EXPECT_NEAR(fine.rpm(), coarse.rpm(), 1e-6);
}

TEST(FanModel, SlowsDownMonotonicallyWithoutUndershoot)
{
    FanModel fan = settledAt(255);
    ASSERT_TRUE(fan.setTarget(51));
    double previous = fan.rpm();
    for (int i = 0; i < 100; ++i)
    {
        fan.advance(250ms);
        EXPECT_LE(fan.rpm(), previous);
        EXPECT_GE(fan.rpm(), 2400.0);
        previous = fan.rpm();
    }
}

TEST(FanModel, FaultStopsTheFanUntilCleared)
{
    FanModel fan = settledAt(255);
    fan.setFault(true);
    EXPECT_DOUBLE_EQ(fan.rpm(), 0.0);
    ASSERT_TRUE(fan.setTarget(200));
    run(fan, 10s);
    EXPECT_DOUBLE_EQ(fan.rpm(), 0.0);

    fan.setFault(false);
    run(fan, 60s);
    EXPECT_DOUBLE_EQ(fan.rpm(), fan.targetRpm());
}

TEST(FanModel, IgnoresNonPositiveTime)
{
    FanModel fan;
    fan.advance(0ms);
    fan.advance(-5s);
    EXPECT_DOUBLE_EQ(fan.rpm(), 0.0);
}
