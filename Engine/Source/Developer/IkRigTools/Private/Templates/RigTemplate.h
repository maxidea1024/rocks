#pragma once

#include "RigTemplateBone.h"
#include "RigTemplateBoneSetting.h"
#include "RigTemplateChain.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 알려진 뼈대 한 종류의 본, 사슬, IK 설정이다(Docs/Design/IkRig 6.5절 — UE FTemplateHierarchy).
// 모두 정적 자료를 가리킨다.
struct RigTemplate {
    // 사용자에게 보이는 이름이다. 제품의 이름이라 번역하지 않는다.
    StringView name;
    Span<const RigTemplateBone> bones;
    Span<const RigTemplateChain> chains;
    Span<const RigTemplateBoneSetting> settings{};
    StringView pelvisBone;
    // 비어 있으면 메시의 첫 본을 루트로 쓴다.
    StringView rootBone{};
};

} // namespace rocks
