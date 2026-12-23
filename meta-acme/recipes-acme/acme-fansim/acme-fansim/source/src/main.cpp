#include "fan_model.hpp"

#include <boost/asio/error.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/system/error_code.hpp>
#include <sdbusplus/asio/connection.hpp>
#include <sdbusplus/asio/object_server.hpp>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>

namespace
{

constexpr auto busName = "xyz.openbmc_project.AcmeFanSim";
constexpr auto sensorRoot = "/xyz/openbmc_project/sensors/";
constexpr std::chrono::milliseconds tick{250};

/** Puts one FanModel on D-Bus. */
class Fan
{
  public:
    Fan(sdbusplus::asio::object_server& server, const std::string& fanName) :
        name(fanName)
    {
        const std::string path =
            std::string(sensorRoot) + "fan_tach/" + name;

        sensor = server.add_interface(path, "xyz.openbmc_project.Sensor.Value");
        sensor->register_property("Value", model.rpm());
        sensor->register_property("MinValue", 0.0);
        sensor->register_property("MaxValue", acme::FanModel::maxRpm);
        sensor->register_property(
            "Unit",
            std::string("xyz.openbmc_project.Sensor.Value.Unit.RPMS"));
        sensor->initialize();

        status = server.add_interface(
            path, "xyz.openbmc_project.State.Decorator.OperationalStatus");
        status->register_property("Functional", true);
        status->initialize();

        pwm = server.add_interface(path, "xyz.openbmc_project.Control.FanPwm");
        pwm->register_property(
            "Target", model.target(),
            [this](const uint64_t& requested, uint64_t& current) {
                if (!model.setTarget(requested))
                {
                    return false; // the caller gets a D-Bus error
                }
                current = requested;
                return true;
            });
        pwm->initialize();

        fault = server.add_interface(path, "com.acme.FanSim.Fault");
        fault->register_property(
            "Enabled", false, [this](const bool& requested, bool& current) {
                current = requested;
                injectFault(requested);
                return true;
            });
        fault->initialize();
    }

    // The property setters capture this.
    Fan(const Fan&) = delete;
    Fan& operator=(const Fan&) = delete;
    Fan(Fan&&) = delete;
    Fan& operator=(Fan&&) = delete;
    ~Fan() = default;

    void advance(std::chrono::duration<double> dt)
    {
        model.advance(dt);
        publish();
    }

  private:
    void injectFault(bool enabled)
    {
        if (enabled == model.fault())
        {
            return;
        }
        model.setFault(enabled);
        status->set_property("Functional", !enabled);
        publish();
        std::cerr << name << (enabled ? ": fault injected, RPM is 0"
                                      : ": fault cleared")
                  << std::endl;
    }

    void publish()
    {
        // Only emits PropertiesChanged if the rounded value changed.
        sensor->set_property("Value", std::round(model.rpm()));
    }

    std::string name;
    acme::FanModel model;
    std::shared_ptr<sdbusplus::asio::dbus_interface> sensor;
    std::shared_ptr<sdbusplus::asio::dbus_interface> status;
    std::shared_ptr<sdbusplus::asio::dbus_interface> pwm;
    std::shared_ptr<sdbusplus::asio::dbus_interface> fault;
};

/** Advances the fans every tick. Uses the measured time, so a late timer does
 *  not slow the simulation down. */
class Ticker
{
  public:
    Ticker(boost::asio::io_context& io, std::array<Fan, 2>& allFans) :
        timer(io), fans(allFans), last(std::chrono::steady_clock::now())
    {
        schedule();
    }

  private:
    void schedule()
    {
        timer.expires_after(tick);
        timer.async_wait([this](const boost::system::error_code& ec) {
            if (ec)
            {
                return;
            }
            const auto now = std::chrono::steady_clock::now();
            for (Fan& fan : fans)
            {
                fan.advance(now - last);
            }
            last = now;
            schedule();
        });
    }

    boost::asio::steady_timer timer;
    std::array<Fan, 2>& fans;
    std::chrono::steady_clock::time_point last;
};

} // namespace

int main()
{
    boost::asio::io_context io;
    auto bus = std::make_shared<sdbusplus::asio::connection>(io);

    sdbusplus::asio::object_server server(bus, /*skipManager=*/true);
    server.add_manager("/xyz/openbmc_project/sensors");

    std::array<Fan, 2> fans{Fan(server, "fan0"), Fan(server, "fan1")};
    Ticker ticker(io, fans);

    // Claim the name last: systemd (Type=dbus) and the ObjectMapper take it as
    // the sign that all objects are there.
    bus->request_name(busName);

    io.run();
    return 0;
}
