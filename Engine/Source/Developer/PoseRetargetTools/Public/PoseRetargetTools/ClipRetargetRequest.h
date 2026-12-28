#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <PoseRetarget/RetargetGameValue.h>

namespace rocks {

// 옮길 에셋과 그 방법이다(Docs/Design/PoseRetarget 6.1절). 가리키는 것은 PlanClipRetarget을 부르는
// 동안만 쓴다.
struct ClipRetargetRequest {
    AssetId retarget;
    // 원본 pose를 평가할 메시와 결과를 받을 메시다. 비율은 이 둘의 기준 pose에서 잰다.
    AssetId sourceMesh;
    AssetId targetMesh;
    Span<const AssetId> assets{};

    // 참이면 처음부터 켜진 프로필을 켜고 profiles는 보지 않는다.
    bool usesDefaultProfiles = true;
    Span<const Name> profiles{};
    // 모든 프레임에 줄 게임 값이다.
    Span<const RetargetGameValue> gameValues{};

    // 새 에셋을 둘 폴더다(예: "/Game/Dwarf/Anims"). 비우면 원본의 폴더다.
    StringView folder{};
    // 원본의 이름에서 replaceFrom을 모두 replaceTo로 바꾸고(ASCII 대소문자는 가리지 않는다 — UE와
    // 같다) 앞뒤에 prefix와 suffix를 붙인다.
    StringView replaceFrom{};
    StringView replaceTo{};
    StringView prefix{};
    StringView suffix{};

    // 같은 경로에 있는 에셋을 고쳐 쓴다. AssetId는 그대로다. 열려 있는 컴포지션은 고치지 않는다.
    bool overwrites = false;
    // 기준 pose에서 움직이지 않은 본의 트랙은 만들지 않는다.
    bool keepsOnlyMovedBones = true;
};

} // namespace rocks
