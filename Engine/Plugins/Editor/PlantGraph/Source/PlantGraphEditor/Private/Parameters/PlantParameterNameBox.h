#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::plant {

class PlantParametersLayout;

// 밖으로 낸 값 parameter의 이름을 고치는 글 칸이다. 비었거나 겹치는 이름은 까닭을 보이고 쓰지
// 않는다. 이름이 밖에서 바뀌면 layout이 줄을 다시 지어 새 칸이 온다.
Result<SharedPtr<ui::Element>>
MakePlantParameterNameBox(Allocator& allocator, const editor::InspectorRowUi& ui,
                          const SharedPtr<PlantParametersLayout>& layout,
                          const Guid& parameter) noexcept;

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
