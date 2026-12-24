#include <Renderer/RendererPolyte.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteLayout.h>

namespace rocks::render {

namespace {

constexpr uint64 PolyteSlotBytes = uint64{polyte_layout::PolyteStreamingPageWords} * sizeof(uint32);
constexpr uint32 PolyteSlotsPerMebibyte = static_cast<uint32>(1024ull * 1024ull / PolyteSlotBytes);
// 셰이더가 버퍼를 32 bit byte 위치로 읽는다.
constexpr uint64 PolyteMaxPageBufferBytes = 4ull * 1024ull * 1024ull * 1024ull - PolyteSlotBytes;

} // namespace

RendererPolyte::RendererPolyte(Allocator& allocator) noexcept : streaming_(allocator) {
}

void RendererPolyte::SetSettings(const PolyteSettings& settings) noexcept {
    settings_ = settings;
    ApplyCapacity();
}

void RendererPolyte::SetCaps(const PolyteCaps& caps) noexcept {
    caps_ = caps;
    ApplyCapacity();
}

uint32 RendererPolyte::PageSlotLimit() const noexcept {
    return static_cast<uint32>(math::Min(caps_.maxBufferBytes, PolyteMaxPageBufferBytes) /
                               PolyteSlotBytes);
}

void RendererPolyte::ApplyCapacity() noexcept {
    const uint32 slots = PageSlotLimit();
    streaming_.SetCapacity(slots,
                           math::Min(settings_.streamingPoolMb * PolyteSlotsPerMebibyte, slots));
}

Result<void> RendererPolyte::Update(uint64 frame) noexcept {
    streaming_.CollectReleased();
    const bool requested = settings_.enabled && streaming_.HasMeshes();
    if (requested && !caps_.supported && !unsupportedReported_) {
        unsupportedReported_ = true;
        Log::Info(LogRenderer,
                  "Polyte needs a device with 64-bit image atomics (D3D12 or Vulkan); Polyte "
                  "meshes are drawn with their fallback meshes (reported once)");
    }

    if (!requested || !caps_.supported) {
        if (active_) {
            active_ = false;
            updatedFrame_ = NumericLimits<uint64>::Max();
            streaming_.Reset();
        }

        return Result<void>::Success();
    }

    active_ = true;
    if (frame == updatedFrame_) {
        return Result<void>::Success();
    }

    updatedFrame_ = frame;
    return streaming_.Update();
}

} // namespace rocks::render
