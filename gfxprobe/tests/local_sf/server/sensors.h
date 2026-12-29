// A stationary virtual device has no physical or dynamic sensors.
#pragma once
#include <android/hardware/sensors/1.0/ISensors.h>
#include <condition_variable>
#include <mutex>
#include <cstdio>

namespace android::hardware::sensors::V1_0 {
class EmptySensors final : public ISensors {
    std::mutex lock;
    std::condition_variable idle;
public:
    Return<void> getSensorsList(getSensorsList_cb cb) override {
        fprintf(stderr, "EmptySensors: getSensorsList count=0\n");
        cb({});
        return Void();
    }
    Return<Result> setOperationMode(OperationMode mode) override {
        return mode == OperationMode::NORMAL ? Result::OK : Result::INVALID_OPERATION;
    }
    Return<Result> activate(int32_t, bool) override { return Result::BAD_VALUE; }
    Return<void> poll(int32_t maxCount, poll_cb cb) override {
        // SensorDevice probes poll(0) during initialization. A positive count
        // waits for events forever, without spinning or inventing samples.
        if (maxCount <= 0) { cb(Result::BAD_VALUE, {}, {}); return Void(); }
        std::unique_lock<std::mutex> guard(lock);
        idle.wait(guard, [] { return false; });
        return Void();
    }
    Return<Result> batch(int32_t, int64_t, int64_t) override { return Result::BAD_VALUE; }
    Return<Result> flush(int32_t) override { return Result::BAD_VALUE; }
    Return<Result> injectSensorData(const Event &) override { return Result::INVALID_OPERATION; }
    Return<void> registerDirectChannel(const SharedMemInfo &, registerDirectChannel_cb cb) override {
        cb(Result::INVALID_OPERATION, 0);
        return Void();
    }
    Return<Result> unregisterDirectChannel(int32_t) override { return Result::BAD_VALUE; }
    Return<void> configDirectReport(int32_t, int32_t, RateLevel, configDirectReport_cb cb) override {
        cb(Result::INVALID_OPERATION, 0);
        return Void();
    }
};
} // namespace android::hardware::sensors::V1_0
