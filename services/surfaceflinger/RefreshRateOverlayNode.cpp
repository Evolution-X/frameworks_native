/*
 * Copyright (C) 2026 crDroid Android Project
 * SPDX-License-Identifier: Apache-2.0
 */

#undef LOG_TAG
#define LOG_TAG "RefreshRateOverlayNode"

#include "RefreshRateOverlayNode.h"

#include <chrono>

#include <android-base/file.h>
#include <android-base/parseint.h>
#include <android-base/properties.h>
#include <android-base/strings.h>
#include <android-base/unique_fd.h>
#include <fcntl.h>
#include <log/log.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace android {

using namespace std::chrono_literals;

namespace {
constexpr auto kPollInterval = 500ms;
constexpr const char* kNodeProperty = "ro.surface_flinger.refresh_rate_overlay_node";
constexpr unsigned int kGetDynamicTe = _IOWR('o', 0x5E, unsigned int);

// OplusParts owns the test_te interrupt. Query its value without toggling it.
std::optional<int> readDynamicTe(base::unique_fd& fd, const std::string& path) {
    if (fd.get() < 0) fd.reset(open(path.c_str(), O_RDONLY | O_CLOEXEC));
    unsigned int rate = 0;
    if (fd.get() < 0 || ioctl(fd.get(), kGetDynamicTe, &rate) < 0) {
        fd.reset();
        return std::nullopt;
    }
    // AA551 reports integer rates up to 120 Hz. Zero means TE is not ready yet.
    if (rate == 0 || rate > 120) return std::nullopt;
    return static_cast<int>(rate);
}
} // namespace

bool RefreshRateOverlayNode::usesOplusAdfr() {
#ifdef OPLUS_ADFR
    return true;
#else
    return false;
#endif
}

std::unique_ptr<RefreshRateOverlayNode> RefreshRateOverlayNode::create() {
    if (usesOplusAdfr()) return std::make_unique<RefreshRateOverlayNode>("/dev/oplus_display");
    std::string path = base::GetProperty(kNodeProperty, "");
    if (path.empty()) {
        return nullptr;
    }
    if (access(path.c_str(), R_OK | W_OK) != 0) {
        ALOGW("%s is not accessible, ignoring", path.c_str());
        return nullptr;
    }
    return std::make_unique<RefreshRateOverlayNode>(std::move(path));
}

RefreshRateOverlayNode::RefreshRateOverlayNode(std::string path) : mPath(std::move(path)) {}

RefreshRateOverlayNode::~RefreshRateOverlayNode() {
    stop();
}

void RefreshRateOverlayNode::start(Callback callback) {
    if (mThread.joinable()) {
        return;
    }
    {
        std::lock_guard lock(mMutex);
        mStopRequested = false;
    }
    mThread = std::thread(&RefreshRateOverlayNode::loop, this, std::move(callback));
}

void RefreshRateOverlayNode::stop() {
    if (!mThread.joinable()) {
        return;
    }
    {
        std::lock_guard lock(mMutex);
        mStopRequested = true;
    }
    mCondition.notify_all();
    mThread.join();
}

void RefreshRateOverlayNode::loop(Callback callback) {
    pthread_setname_np(pthread_self(), "RRONodePoll");
    const bool adfr = usesOplusAdfr();
    base::unique_fd panel;
    if (!adfr) write("1");

    bool firstSample = true;
    std::optional<int> last;
    std::unique_lock lock(mMutex);
    while (!mStopRequested) {
        lock.unlock();
        const auto value = adfr ? readDynamicTe(panel, mPath) : read();
        if (adfr && (firstSample || value.has_value() != last.has_value())) {
            ALOGI("Refresh rate overlay using %s", value ? "Oplus ADFR" : "Android fallback");
        }
        firstSample = false;
        if (value != last && (adfr || (value && *value > 0))) {
            // Clear the panel reading on failure so a stale idle rate cannot stick.
            last = value;
            callback(Fps::fromValue(static_cast<float>(value.value_or(0))));
        }
        lock.lock();
        mCondition.wait_for(lock, kPollInterval, [this] { return mStopRequested; });
    }
    lock.unlock();

    if (!adfr) write("0");
}

std::optional<int> RefreshRateOverlayNode::read() const {
    std::string content;
    int value = 0;
    if (!base::ReadFileToString(mPath, &content) ||
        !base::ParseInt(base::Trim(content), &value)) {
        return std::nullopt;
    }
    return value;
}

void RefreshRateOverlayNode::write(const char* value) const {
    if (!base::WriteStringToFile(value, mPath)) {
        ALOGW("Failed to write %s to %s", value, mPath.c_str());
    }
}

} // namespace android
