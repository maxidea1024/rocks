#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::plant {

// 줄기를 미는 높이 그림이다(Docs/Design/Foliage 20.3절 — UE ExtractDisplacementData). 정점은
// texel보다 훨씬 드물므로 반씩 줄인 단계들을 함께 지닌다. 채운 뒤 바뀌지 않아 여러 스레드가 함께
// 읽는다.
//
// 사용 예:
//   PlantHeightMap map(allocator);
//   if (auto filled = map.Fill(width, height, Move(values)); !filled) { return filled; }
//   const float value = map.Sample(uv, map.LevelFor(1.0f / sides));
class PlantHeightMap {
public:
    // 이보다 긴 변은 줄여 지닌다.
    static constexpr uint32 MaxSide = 2048;

    explicit PlantHeightMap(Allocator& allocator) noexcept
        : levels_(allocator), values_(allocator) {
    }

    // values는 위 줄부터 width × height개다. isSrgb는 그림에 sRGB가 켜져
    // 있었는지다. 값은 그대로 쓴다. 오류: 크기가 0이거나 수가 다르거나 비유한 값이 있으면
    // InvalidArgument, 할당 실패. 그러면 이 값은 그대로다.
    ROCKS_PLANTGRAPHTOOLS_API Result<void> Fill(uint32 width, uint32 height, Array<float>&& values,
                                                bool isSrgb = false) noexcept;

    // 이웃한 정점이 그림의 너비의 span만큼 떨어져 있을 때 읽을 단계다.
    ROCKS_PLANTGRAPHTOOLS_API uint32 LevelFor(float span) const noexcept;

    // uv의 높이다. 그림 밖은 감는다. level은 LevelFor의 것이다. 채우지 않았거나 uv가 유한하지
    // 않으면 0이다.
    ROCKS_PLANTGRAPHTOOLS_API float Sample(const Vec2& uv, uint32 level) const noexcept;

    bool IsEmpty() const noexcept {
        return levels_.IsEmpty();
    }

    bool IsSrgb() const noexcept {
        return isSrgb_;
    }

    // 내용의 지문이다.
    const ContentHash& Hash() const noexcept {
        return hash_;
    }

private:
    struct Level {
        usize first = 0;
        uint32 width = 0;
        uint32 height = 0;
    };

    Array<Level> levels_;
    Array<float> values_;
    ContentHash hash_{};
    bool isSrgb_ = false;
};

} // namespace rocks::plant
