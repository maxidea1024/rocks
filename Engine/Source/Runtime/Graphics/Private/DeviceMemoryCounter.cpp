#include <Graphics/DeviceMemoryCounter.h>

#include <Platform/Atomics.h>

namespace rocks::graphics {

namespace {

using platform::MemoryOrder;

} // namespace

void DeviceMemoryCounter::Add(uint64 bytes, bool isStreamed) noexcept {
    (void)platform::AtomicFetchAdd<MemoryOrder::AcquireRelease>(
        isStreamed ? &streamedBytes_ : &otherBytes_, bytes);
}

void DeviceMemoryCounter::BeginRetiring(uint64 bytes) noexcept {
    (void)platform::AtomicFetchAdd<MemoryOrder::AcquireRelease>(&retiringBytes_, bytes);
}

void DeviceMemoryCounter::Remove(uint64 bytes, bool isStreamed, bool isRetiring) noexcept {
    // 기다리는 몫을 나중에 뺀다. 그 사이에 읽으면 "해제를 기다리는 것이 남았다"로 보일 뿐이다.
    // 거꾸로 하면 다 해제됐는데 메모리는 아직 그대로인 것으로 읽힌다.
    (void)platform::AtomicFetchSub<MemoryOrder::AcquireRelease>(
        isStreamed ? &streamedBytes_ : &otherBytes_, bytes);
    if (isRetiring) {
        (void)platform::AtomicFetchSub<MemoryOrder::AcquireRelease>(&retiringBytes_, bytes);
    }
}

DeviceMemoryUsage DeviceMemoryCounter::Usage() const noexcept {
    DeviceMemoryUsage usage;
    // 기다리는 몫을 먼저 읽는다. 0이면 그 뒤에 읽는 streamedTextureBytes에는 놓은 것이 없다.
    usage.retiringStreamedBytes = platform::AtomicLoad<MemoryOrder::Acquire>(&retiringBytes_);
    usage.streamedTextureBytes = platform::AtomicLoad<MemoryOrder::Acquire>(&streamedBytes_);
    usage.otherBytes = platform::AtomicLoad<MemoryOrder::Acquire>(&otherBytes_);
    return usage;
}

} // namespace rocks::graphics
