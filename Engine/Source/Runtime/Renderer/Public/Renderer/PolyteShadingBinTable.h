#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <Renderer/BasePassDrawState.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

// 셰이딩 bin 번호가 섹션 상태 word의 16 bit다. 0은 "셰이딩하지 않음"이다.
inline constexpr uint32 PolyteShadingBinCapacity = (1u << 16) - 1u;

// 함께 셰이딩하는 픽셀의 묶음이다. 이것이 같으면 base pass의 그리기 상태가 같다.
struct PolyteShadingKey {
    // 그리는 머티리얼이다(대체했으면 엔진 기본 머티리얼).
    RenderMaterialId material;
    BasePassDrawState state;
    // 섹션이 읽는 라이트맵 atlas다. 라이트맵이 없거나 머티리얼이 정적 조명을 받지 않으면 null이다.
    // 그리기마다 묶는 텍스처라 atlas가 다르면 bin도 다르다(Renderer 30.8.1절).
    RenderLightmapAtlasId lightmapAtlas;

    bool operator==(const PolyteShadingKey&) const noexcept = default;
};

struct PolyteShadingKeyHash {
    uint64 operator()(const PolyteShadingKey& key) const noexcept;
};

// view가 셰이딩할 bin 하나다.
struct PolyteShadingBin {
    uint32 number = 0;
    PolyteShadingKey key;
};

// bin 번호로 찾는 테이블의 줄 수다. bins는 번호 오름차순이다.
inline uint32 PolyteBinLimitOf(Span<const PolyteShadingBin> bins) noexcept {
    return bins.IsEmpty() ? 0u : bins[bins.Size() - 1].number + 1u;
}

// 장면 하나의 셰이딩 bin 번호다(Docs/Design/Polyte 6.2.1절). 쓰는 섹션이 있는 동안 번호가 바뀌지
// 않는다.
//
// 사용 예:
//   auto bin = bins.Acquire(key);     // 같은 키는 같은 번호다
//   bins.Release(bin.Value());        // 마지막이면 번호를 다시 쓴다
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteShadingBinTable {
public:
    explicit PolyteShadingBinTable(Allocator& allocator,
                                   uint32 capacity = PolyteShadingBinCapacity) noexcept;

    // 키의 번호를 주고 쓰는 수를 하나 늘린다. 자리가 없으면 0이다. 오류: 할당 실패(모두 그대로).
    Result<uint32> Acquire(const PolyteShadingKey& key) noexcept;

    // Acquire가 준 번호를 하나 놓는다. 0은 무동작이다.
    void Release(uint32 bin) noexcept;

    // 쓰는 번호의 키다.
    const PolyteShadingKey& KeyOf(uint32 bin) const noexcept {
        return entries_[bin - 1].key;
    }

    // 쓰는 번호는 모두 이보다 작다.
    uint32 NumberLimit() const noexcept {
        return numbers_.Size() + 1;
    }

private:
    struct Entry {
        PolyteShadingKey key;
        uint32 users = 0;
    };

    // 차례가 번호 - 1이다.
    Array<Entry> entries_;
    HashMap<PolyteShadingKey, uint32, PolyteShadingKeyHash> numberOf_;
    ElementRangeAllocator numbers_;
};

} // namespace rocks::render
