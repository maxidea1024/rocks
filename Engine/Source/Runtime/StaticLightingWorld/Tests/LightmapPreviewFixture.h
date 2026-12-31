#pragma once

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>
#include <TestSupport/Test.h>

// 굽는 중의 미리보기를 만드는 시험 지원이다(Docs/Design/Ignis 14.20.6절, 공개 헤더가 아니다).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::lightmap_preview_test {

// failAt번째 할당을 실패시키는 allocator다(0이면 실패시키지 않는다).
class FailingAllocator final : public Allocator {
public:
    explicit FailingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override {
        ++allocations;
        return allocations == failAt ? Result<void*>::Failure(ErrorCode::OutOfMemory)
                                     : inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    uint64 allocations = 0;
    uint64 failAt = 0;

private:
    Allocator& inner_;
};

inline LightBakeKey PreviewKey(uint64 low) noexcept {
    LightBakeKey key;
    key.high = 0x51;
    key.low = low;
    return key;
}

// texel마다 다른 값이다. half는 색 0, 방향 1, 하늘 가림 2다.
inline uint16 PreviewTexelBits(uint32 atlas, uint32 x, uint32 y, uint32 half,
                               uint32 channel) noexcept {
    return static_cast<uint16>(1 + channel + 4 * half + 16 * atlas + 64 * x + 4096 * y);
}

// region을 PreviewTexelBits에 round를 더한 값으로 채운다.
inline bool WritePreview(LightmapPreview& preview, const LightmapPreviewRegion& region,
                         uint16 round = 0) noexcept {
    SystemAllocator allocator;
    Array<Float16> color(allocator);
    Array<Float16> direction(allocator);
    Array<Color> sky(allocator);
    bool isFilled = true;
    for (uint32 y = 0; y < region.height; ++y) {
        for (uint32 x = 0; x < region.width; ++x) {
            const auto bits = [&](uint32 half, uint32 channel) noexcept {
                return static_cast<uint16>(
                    PreviewTexelBits(region.atlas, region.x + x, region.y + y, half, channel) +
                    round);
            };
            for (uint32 channel = 0; channel < LightmapPreview::CoefficientChannels; ++channel) {
                isFilled = isFilled &&
                           color.TryPushBack(Float16::FromBits(bits(0, channel))).IsOk() &&
                           direction.TryPushBack(Float16::FromBits(bits(1, channel))).IsOk();
            }

            const Color occlusion{static_cast<uint8>(bits(2, 0)), static_cast<uint8>(bits(2, 1)),
                                  static_cast<uint8>(bits(2, 2)), static_cast<uint8>(bits(2, 3))};
            isFilled =
                isFilled && (!preview.Desc().hasSkyOcclusion || sky.TryPushBack(occlusion).IsOk());
        }
    }

    return isFilled && preview.Write(region, color.View(), direction.View(), sky.View()).IsOk();
}

// 모든 atlas를 채운다.
inline bool WriteWholePreview(LightmapPreview& preview, uint16 round = 0) noexcept {
    for (uint32 atlas = 0; atlas < preview.Desc().atlases.Size(); ++atlas) {
        const LightmapPreviewDesc::AtlasSize& size = preview.Desc().atlases[atlas];
        if (!WritePreview(preview, LightmapPreviewRegion{atlas, 0, 0, size.width, size.height},
                          round)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::lightmap_preview_test

#endif
