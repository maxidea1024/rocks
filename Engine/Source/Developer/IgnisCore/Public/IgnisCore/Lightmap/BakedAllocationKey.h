#pragma once

#include <Base/Types.h>
#include <Core/Hash/ContentHash.h>

namespace rocks::ignis {

// 할당 파일이 어떤 입력에서 나왔는지다. 모두 같을 때만 다시 쓴다(Docs/Design/Ignis 14.15.2절).
// 백엔드와 표본 수는 단위 해시가 덮는다.
struct BakedAllocationKey {
    friend constexpr bool operator==(const BakedAllocationKey&,
                                     const BakedAllocationKey&) noexcept = default;

    ContentHash sceneRevision;
    uint32 postProcessVersion = 0;
    // denoiser 신원(BakeDenoiser::Identity) 문자열의 해시다.
    ContentHash denoiser;
    // BakeScene::allocations 번호다.
    uint32 allocation = 0;
    // 테두리를 포함한 크기(texel)다.
    uint32 width = 0;
    uint32 height = 0;
    // 쓴 단위 파일의 해시를 번호 순서로 이은 것의 해시다(HashBakeUnits).
    ContentHash units;
};

} // namespace rocks::ignis
