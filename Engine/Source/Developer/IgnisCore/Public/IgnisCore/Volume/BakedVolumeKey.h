#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>

namespace rocks::ignis {

// 볼륨 파일이 어떤 입력에서 나왔는지다. 모두 같을 때만 다시 쓴다(Docs/Design/Ignis 14.18.7절).
// 벽돌 나무와 백엔드, 표본 수는 단위 해시가 덮는다.
struct BakedVolumeKey {
    friend constexpr bool operator==(const BakedVolumeKey&,
                                     const BakedVolumeKey&) noexcept = default;

    ContentHash sceneRevision;
    uint32 postProcessVersion = 0;
    // 볼륨 단위 파일의 해시를 번호 순서로 이은 것의 해시다(HashBakeUnits).
    ContentHash units;
};

} // namespace rocks::ignis
