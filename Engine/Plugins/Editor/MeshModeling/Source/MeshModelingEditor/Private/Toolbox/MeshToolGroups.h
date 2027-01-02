#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

class MeshToolRegistry;

// Toolbox의 묶음 하나를 보이는 이름과 그림이다.
struct MeshToolGroupLook {
    Text name{};
    Text toolTip{};
    ui::VectorImageKey icon{};
};

// 도구가 하나라도 있는 묶음을 보이는 차례로 담는다(Docs/Design/MeshModeling 4.2절: Skin, Deform,
// Model, Mesh, Bake, Misc, 그 밖은 처음 나온 차례). 글은 도구의 등록이 살아 있는 동안 유효하다.
// 오류: 할당 실패(groups는 빈다).
Result<void> CollectMeshToolGroups(const MeshToolRegistry& registry,
                                   Array<StringView>& groups) noexcept;

// 모르는 묶음은 id를 그대로 이름으로 쓴다.
MeshToolGroupLook LookOfMeshToolGroup(StringView group) noexcept;

} // namespace rocks::editor
