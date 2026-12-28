#include <Renderer/RayHitBins.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Renderer/RendererLog.h>

namespace rocks::render {

namespace {

constexpr uint64 PackedHandleOf(const SlotHandle& slot) noexcept {
    return static_cast<uint64>(slot.generation) << 32 | static_cast<uint64>(slot.index);
}

} // namespace

uint64 RayHitBinKeyHash::operator()(const RayHitBinKey& key) const noexcept {
    uint64 hash = HashCombine(MixHash(PackedHandleOf(key.mesh.slot)), key.section);
    hash = HashCombine(hash, PackedHandleOf(key.material.slot));
    hash = HashCombine(hash, key.scene.session);
    hash = HashCombine(hash, uint64{key.scene.worldEpoch} << 32 | key.scene.index);
    hash = HashCombine(hash, key.row);
    hash = HashCombine(hash, key.splineMesh ? 1u : 0u);
    return HashCombine(hash, PackedHandleOf(key.view.slot));
}

RayHitBins::RayHitBins(Allocator& allocator) noexcept
    : bins_(allocator), freeBins_(allocator), binOfKey_(allocator) {
}

void RayHitBins::BeginRequests(uint64 frame) noexcept {
    if (frame_ == frame) {
        return;
    }

    frame_ = frame;
    for (uint32 bin = 0; bin < Count(); ++bin) {
        if (bins_[bin].serial != 0 && frame > bins_[bin].requestedFrame + RayHitBinKeepFrames) {
            Release(bin);
        }
    }
}

Result<void> RayHitBins::Request(RayHitBinRef& ref, const RayHitBinKey& key,
                                 const RayTerrainGeometry& terrain) noexcept {
    if (!Holds(ref) || bins_[ref.bin].key != key) {
        ref = RayHitBinRef{};
        const uint32* const found = binOfKey_.Find(key);
        auto bin = found != nullptr ? Result<uint32>::Success(*found) : Acquire(key);
        if (!bin) {
            return Result<void>::Failure(bin.Error());
        }

        if (bin.Value() == NoRayHitBin) {
            return Result<void>::Success();
        }

        ref = RayHitBinRef{bin.Value(), bins_[bin.Value()].serial};
    }

    bins_[ref.bin].requestedFrame = frame_;
    bins_[ref.bin].terrain = terrain;
    return Result<void>::Success();
}

void RayHitBins::RemoveMesh(RenderMeshId id) noexcept {
    for (uint32 bin = 0; bin < Count(); ++bin) {
        // 지형의 묶음은 메시가 비어 있어 같은 id가 없다.
        if (bins_[bin].serial != 0 && bins_[bin].key.mesh == id) {
            Release(bin);
        }
    }
}

void RayHitBins::Clear() noexcept {
    bins_.Clear();
    freeBins_.Clear();
    binOfKey_.Clear();
}

bool RayHitBins::Holds(const RayHitBinRef& ref) const noexcept {
    return ref.bin < bins_.Size() && ref.serial != 0 && bins_[ref.bin].serial == ref.serial;
}

// 빈 번호를 하나 준다. 상한에 닿았으면 NoRayHitBin이다.
Result<uint32> RayHitBins::Acquire(const RayHitBinKey& key) noexcept {
    using Out = Result<uint32>;
    if (freeBins_.IsEmpty()) {
        const uint32 added = Count();
        if (added == MaxRayHitBins) {
            if (!fullReported_) {
                fullReported_ = true;
                Log::Warning(LogRenderer,
                             "The ray scene has more than {Count} groups of sections to shade at "
                             "ray hits; rays do not see the materials of the rest (reported once)",
                             MaxRayHitBins);
            }

            return Out::Success(NoRayHitBin);
        }

        // 놓을 때 할당하지 않도록 번호를 늘리면서 자리를 잡는다.
        if (auto reserved = freeBins_.TryEnsureCapacity(usize{added} + 1); !reserved) {
            return Out::Failure(reserved.Error());
        }

        if (auto pushed = bins_.TryPushBack(RayHitBin{}); !pushed) {
            return Out::Failure(pushed.Error());
        }

        (void)freeBins_.TryPushBack(added);
    }

    const uint32 number = freeBins_.Last();
    if (auto inserted = binOfKey_.Insert(key, number); !inserted) {
        return Out::Failure(inserted.Error());
    }

    (void)freeBins_.TryResize(freeBins_.Size() - 1);
    RayHitBin& bin = bins_[number];
    bin = RayHitBin{};
    bin.key = key;
    bin.serial = nextSerial_++;
    return Out::Success(number);
}

void RayHitBins::Release(uint32 bin) noexcept {
    (void)binOfKey_.Erase(bins_[bin].key);
    bins_[bin] = RayHitBin{};
    (void)freeBins_.TryPushBack(bin);
}

} // namespace rocks::render
