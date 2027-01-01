#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

struct LightmapUvTexels;

} // namespace rocks

namespace rocks::editor {

// 이보다 촘촘한 격자는 texel을 묶어 한 변을 이 수 아래로 줄인다.
inline constexpr uint32 LightmapUvMarksMaxSide = 512;

// UV 공간에서 빨갛게 칠할 네모다. min < max이고 0–1 안이다.
struct LightmapUvMark {
    Vec2 min{};
    Vec2 max{};

    friend constexpr bool operator==(const LightmapUvMark&,
                                     const LightmapUvMark&) noexcept = default;
};

// 잘못된 texel을 UV 상자에 칠할 네모로 바꾼다(Docs/Design/Ignis 14.19.7절). 앞 내용은 버린다.
// - 가장자리 한 texel은 UV 0–1 밖이라 뺀다(해상도 1·2에는 가장자리가 없다).
// - 안쪽 한 변이 LightmapUvMarksMaxSide를 넘으면 정수 배로 묶고, 묶음 안에 하나라도 있으면 칠한다.
// - 가로로 이어진 것은 네모 하나로 합친다.
//
// 예:
//   LightmapUvTexels found(allocator);
//   ...FindLightmapUvTexels(surface, 64, found)...
//   Array<LightmapUvMark> marks(allocator);
//   if (auto made = CollectLightmapUvMarks(found, marks); made) { box.SetMarks(Move(marks)); }
//
// 오류: 할당 실패(out은 빈다).
Result<void> CollectLightmapUvMarks(const LightmapUvTexels& texels,
                                    Array<LightmapUvMark>& out) noexcept;

} // namespace rocks::editor
