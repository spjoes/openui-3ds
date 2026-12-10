#include "openui3ds/hardware.hpp"

#include <algorithm>
#include <cmath>

#ifdef __3DS__
#include <3ds.h>
#endif

namespace openui3ds {

HardwareMonitor::~HardwareMonitor() {
    shutdown();
}

bool HardwareMonitor::init() {
    if (initialized_) return true;
#ifdef __3DS__
    ptmuInit();
    acInit();
    HIDUSER_EnableAccelerometer();
    HIDUSER_EnableGyroscope();
    snap_.platform = "Nintendo 3DS";
#else
    snap_.platform = "3DS Simulator (Desktop)";
#endif
    initialized_ = true;
    return true;
}

void HardwareMonitor::shutdown() {
    if (!initialized_) return;
#ifdef __3DS__
    HIDUSER_DisableGyroscope();
    HIDUSER_DisableAccelerometer();
    acExit();
    ptmuExit();
#endif
    initialized_ = false;
}

void HardwareMonitor::update(uint64_t nowMs, float slider3D) {
    if (startMs_ == 0) startMs_ = nowMs;
    snap_.uptimeSeconds = (nowMs - startMs_) / 1000;
    snap_.slider3D = slider3D;

#ifdef __3DS__
    u8 battLevel = 0;
    if (R_SUCCEEDED(PTMU_GetBatteryLevel(&battLevel))) {
        // PTMU returns 0..5; map cleanly to percentage
        static const int kBattMap[6] = {5, 15, 35, 60, 85, 100};
        snap_.batteryPercent = kBattMap[std::min<u8>(battLevel, 5)];
    }
    u8 charging = 0;
    if (R_SUCCEEDED(PTMU_GetBatteryChargeState(&charging))) {
        snap_.charging = (charging != 0);
    }
    u32 wifiStatus = 0;
    if (R_SUCCEEDED(ACU_GetWifiStatus(&wifiStatus))) {
        snap_.wifiLevel = static_cast<int>(std::min<u32>(wifiStatus, 3));
    }

    accelVector accel{};
    hidAccelRead(&accel);
    // 3DS accelerometer raw ~512 per G
    snap_.accelX = std::clamp(static_cast<float>(accel.x) / 512.0f, -1.0f, 1.0f);
    snap_.accelY = std::clamp(static_cast<float>(accel.y) / 512.0f, -1.0f, 1.0f);
    snap_.accelZ = std::clamp(static_cast<float>(accel.z) / 512.0f, -1.0f, 1.0f);

    angularRate gyro{};
    hidGyroRead(&gyro);
    snap_.gyroX = static_cast<float>(gyro.x) / 14.375f;
    snap_.gyroY = static_cast<float>(gyro.y) / 14.375f;
    snap_.gyroZ = static_cast<float>(gyro.z) / 14.375f;

    // Smooth low-pass filter on tilt for comfortable holographic parallax
    tiltX_ = tiltX_ * 0.85f + snap_.accelX * 0.15f;
    tiltY_ = tiltY_ * 0.85f + snap_.accelY * 0.15f;
#else
    // Desktop simulator: gentle live telemetry so hardware Query demos work out of the box
    float t = static_cast<float>(nowMs % 60000) / 1000.0f;
    snap_.batteryPercent = 85;
    snap_.charging = true;
    snap_.wifiLevel = 3;
    snap_.accelX = std::sin(t * 0.7f) * 0.25f;
    snap_.accelY = std::cos(t * 0.5f) * 0.15f;
    snap_.accelZ = 0.95f;
    snap_.gyroX = std::cos(t * 0.7f) * 4.0f;
    snap_.gyroY = -std::sin(t * 0.5f) * 3.0f;
    snap_.gyroZ = 0.0f;
    tiltX_ = snap_.accelX;
    tiltY_ = snap_.accelY;
#endif
}

void HardwareMonitor::registerOpenUITools(openui::Session& session) const {
    session.registerTool("3ds_hardware", [this](const openui::Value&) -> openui::ToolCallResult {
        using openui::Value;
        Value data = Value::makeObject({
            {"platform",       Value::makeString(snap_.platform)},
            {"batteryPercent", Value::makeNumber(snap_.batteryPercent)},
            {"charging",       Value::makeBool(snap_.charging)},
            {"wifiLevel",      Value::makeNumber(snap_.wifiLevel)},
            {"slider3D",       Value::makeNumber(std::round(snap_.slider3D * 100.0))},
            {"accelX",         Value::makeNumber(std::round(snap_.accelX * 100.0) / 100.0)},
            {"accelY",         Value::makeNumber(std::round(snap_.accelY * 100.0) / 100.0)},
            {"accelZ",         Value::makeNumber(std::round(snap_.accelZ * 100.0) / 100.0)},
            {"gyroX",          Value::makeNumber(std::round(snap_.gyroX * 10.0) / 10.0)},
            {"gyroY",          Value::makeNumber(std::round(snap_.gyroY * 10.0) / 10.0)},
            {"uptimeSeconds",  Value::makeNumber(static_cast<double>(snap_.uptimeSeconds))}
        });
        return {true, std::move(data), ""};
    });
}

} // namespace openui3ds
