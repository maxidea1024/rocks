#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Object/AssetId.h>

namespace rocks {

// component 하나의 병합 결과에 들어간 패치 하나의 기록이다(Docs/Design/Terrain 15.7절). 병합이
// 적고, 지금의 패치와 견주어 다시 병합할지 정한다. 식별은 (key, level, levelInstance)이고 배열은
// Less의 순서로 둔다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainAppliedPatch {
    // 레벨 안에서 패치를 가리키는 키(TerrainPatchComponent::PatchKey)와 붙은 edit layer다.
    Guid key;
    Guid layer;
    // 패치가 든 레벨 에셋과 레벨 인스턴스다. component와 같은 레벨이면 둘 다 비었다.
    AssetId level;
    Guid levelInstance;
    // 병합에 넣은 값의 해시다. 0이면 그 종류의 병합 결과에 이 패치가 없다.
    ContentHash heightState;
    ContentHash weightState;
    // 패치가 든 레벨이 로드되지 않은 채 병합해 패치가 빠졌다. 이런 component는 쿠킹하지 않는다.
    bool missing = false;

    // 남길 내용이 없는 행인지다.
    constexpr bool IsEmpty() const noexcept {
        return !missing && heightState == ContentHash{} && weightState == ContentHash{};
    }

    // 같은 패치의 행인지다.
    constexpr bool IsSamePatch(const TerrainAppliedPatch& other) const noexcept {
        return key == other.key && level == other.level && levelInstance == other.levelInstance;
    }

    static constexpr bool Less(const TerrainAppliedPatch& left,
                               const TerrainAppliedPatch& right) noexcept {
        if (left.key != right.key) {
            return GuidLess(left.key, right.key);
        }

        return left.level != right.level ? GuidLess(left.level.value, right.level.value)
                                         : GuidLess(left.levelInstance, right.levelInstance);
    }

    friend constexpr bool operator==(const TerrainAppliedPatch&,
                                     const TerrainAppliedPatch&) noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
