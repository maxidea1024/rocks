#pragma once

#include <AnimationTools/AnimationNameEditing.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 쓰는 곳을 찾을 이름이다(Docs/Design/MeshEditor 17.12절 MX9h3 6).
struct NameUse {
    AnimationNameKind kind = AnimationNameKind::Curve;
    // 비면 종류만 보인다.
    StringView name{};
    // 커브가 morph target이나 머티리얼 파라미터를 움직이는지다. 그것도 함께 찾는다.
    bool morphTargets = false;
    bool materials = false;
};

} // namespace rocks::editor
