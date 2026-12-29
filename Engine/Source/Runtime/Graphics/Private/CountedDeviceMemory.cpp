#include <Graphics/CountedDeviceMemory.h>

namespace rocks::graphics {

CountedDeviceMemory::CountedDeviceMemory(DeviceMemoryCounter& counter, uint64 bytes,
                                         bool isStreamed) noexcept
    : counter_(&counter), bytes_(bytes), isStreamed_(isStreamed) {
    counter.Add(bytes, isStreamed);
}

CountedDeviceMemory::~CountedDeviceMemory() noexcept {
    Release();
}

CountedDeviceMemory::CountedDeviceMemory(CountedDeviceMemory&& other) noexcept
    : counter_(other.counter_), bytes_(other.bytes_), isStreamed_(other.isStreamed_),
      isRetiring_(other.isRetiring_) {
    other.counter_ = nullptr;
    other.bytes_ = 0;
}

CountedDeviceMemory& CountedDeviceMemory::operator=(CountedDeviceMemory&& other) noexcept {
    if (this != &other) {
        Release();
        counter_ = other.counter_;
        bytes_ = other.bytes_;
        isStreamed_ = other.isStreamed_;
        isRetiring_ = other.isRetiring_;
        other.counter_ = nullptr;
        other.bytes_ = 0;
    }

    return *this;
}

void CountedDeviceMemory::BeginRetiring() noexcept {
    if (counter_ != nullptr && isStreamed_ && !isRetiring_) {
        isRetiring_ = true;
        counter_->BeginRetiring(bytes_);
    }
}

void CountedDeviceMemory::Release() noexcept {
    if (counter_ != nullptr) {
        counter_->Remove(bytes_, isStreamed_, isRetiring_);
        counter_ = nullptr;
        bytes_ = 0;
    }
}

} // namespace rocks::graphics
