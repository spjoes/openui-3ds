#pragma once

#include "openui/runtime.hpp"

#include <cstdint>
#include <string>

namespace openui3ds {

struct HardwareSnapshot {
    int batteryPercent = 100;   // 0..100 (mapped from 3DS PTMU 0..5 levels)
    bool charging = false;
    int wifiLevel = 3;          // 0..3
    float slider3D = 0.0f;      // 0.0..1.0
    float accelX = 0.0f;        // normalized -1..1
    float accelY = 0.0f;
    float accelZ = 1.0f;
    float gyroX = 0.0f;
    float gyroY = 0.0f;
    float gyroZ = 0.0f;
    uint64_t uptimeSeconds = 0;
    std::string platform = "Nintendo 3DS";
};

// On-device Nintendo 3DS hardware telemetry & motion sensor reader.
// Uses libctru (ptmu, ac, HIDUSER_EnableAccelerometer/Gyroscope) on 3DS hardware,
// and provides a realistic live simulation on the desktop SDL2 simulator.
class HardwareMonitor {
public:
    HardwareMonitor() = default;
    ~HardwareMonitor();

    bool init();
    void shutdown();

    // Poll hardware sensors once per frame; returns smoothed tilt offsets for gyro parallax
    void update(uint64_t nowMs, float slider3D);

    const HardwareSnapshot& snapshot() const { return snap_; }
    float smoothedTiltX() const { return tiltX_; }
    float smoothedTiltY() const { return tiltY_; }

    // Register standard OpenUI 1.0 Host Query tool "3ds_hardware" on any Session.
    // Fits spec/language.md section 6.1 & 6.4 (e.g. `hw = Query("3ds_hardware", {}, {...}, 1)`).
    void registerOpenUITools(openui::Session& session) const;

private:
    bool initialized_ = false;
    uint64_t startMs_ = 0;
    HardwareSnapshot snap_;
    float tiltX_ = 0.0f;
    float tiltY_ = 0.0f;
};

} // namespace openui3ds
