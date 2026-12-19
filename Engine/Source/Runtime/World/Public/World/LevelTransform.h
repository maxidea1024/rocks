#pragma once

#include <Core/Math/Transform.h>

// 레벨 Transform 규칙이다(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T1a — UE
// FLevelUtils::ApplyLevelTransform, Engine/Private/LevelUtils.cpp:462-492). 옮긴 자리에 편입한
// Level(World::GetLevelTransform)의 Scene Component 상대 Transform을 바꾸는 성분 규칙이다. 편입
// (AdoptLevel), 레벨 배치 펼치기, 저장 역변환이 모두 이 함수를 쓴다 — 행렬 곱(TryMultiply)은
// 회전과 비균등 scale이 함께 있으면 결과가 달라서 쓰지 않는다.
//
// 사용 예:
//   const LevelTransformParts parts = LevelTransformPartsFor(hasParent, absLocation, absRotation,
//                                                            absScale);
//   const Transform moved = ApplyLevelTransformTo(levelTransform, relative, parts);
//   const Transform back = RemoveLevelTransformFrom(levelTransform, moved, parts);
namespace rocks {

// 옮길 성분이다. 부모 없는 Component는 셋 모두, 부모 있는 Component는 absolute 성분만이다.
struct LevelTransformParts {
    bool location = false;
    bool rotation = false;
    bool scale = false;

    bool Any() const noexcept {
        return location || rotation || scale;
    }

    static constexpr LevelTransformParts All() noexcept {
        return LevelTransformParts{true, true, true};
    }
};

// UE FTransform::Equals의 기본 허용 오차(KINDA_SMALL_NUMBER)다.
inline constexpr double LevelTransformIdentityTolerance = 1.0e-4;

// 최종 부모 유무와 absolute 플래그로 옮길 성분을 고른다(UE 규칙 — 부모가 없으면 모두, 있으면
// absolute 성분만).
ROCKS_WORLD_API LevelTransformParts LevelTransformPartsFor(bool hasParent, bool absoluteLocation,
                                                           bool absoluteRotation,
                                                           bool absoluteScale) noexcept;

// relative의 parts 성분을 level로 옮긴다: 위치 level.TransformPoint(위치), 회전 level.rotation *
// 회전, scale level.scale * scale(성분별). 고르지 않은 성분은 그대로다.
ROCKS_WORLD_API Transform ApplyLevelTransformTo(const Transform& level, const Transform& relative,
                                                LevelTransformParts parts) noexcept;

// ApplyLevelTransformTo의 정확한 역이다(저장 역변환·배치 Capture): 위치 level.rotation⁻¹(위치 −
// level.translation) / level.scale, 회전 level.rotation⁻¹ * 회전, scale 성분별 나눗셈. 고르지 않은
// 성분은 그대로다. **UE와 다르다** — UE는 FTransform::Inverse로 만든 역 Transform을 같은 규칙에
// 넣어 회전과 비균등 scale이 함께 있으면 원래 값으로 돌아오지 않는다. level은
// IsAcceptableLevelTransform이어야 한다(0 scale은 역이 없다).
ROCKS_WORLD_API Transform RemoveLevelTransformFrom(const Transform& level, const Transform& moved,
                                                   LevelTransformParts parts) noexcept;

// UE FTransform::Equals(Identity)와 같은 판정이다(회전은 q·−q를 같게 본다, 허용 오차
// LevelTransformIdentityTolerance).
ROCKS_WORLD_API bool IsIdentityLevelTransform(const Transform& level) noexcept;

// 편입에 받을 수 있는 레벨 Transform인지다: 모든 성분이 유한하고 회전이 단위 quaternion이며 scale
// 성분 중 0이 없다(음수 — 거울은 받는다, 0은 역변환이 없다).
ROCKS_WORLD_API bool IsAcceptableLevelTransform(const Transform& level) noexcept;

} // namespace rocks
