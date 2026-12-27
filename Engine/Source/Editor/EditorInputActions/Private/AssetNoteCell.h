#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 값 칸이 에셋 칸을 만들 재료다.
InspectorRowUi AssetRowUi(const InspectorValueArgs& args) noexcept;

// 에셋 칸 box 아래에 알림 한 줄을 둔 값 칸이다. 에셋 칸만으로 드러나지 않는 상태를 알린다. note가
// 빈 글을 돌려주는 동안에는 줄이 없다. 값이 바뀌면 refresh를 부르고 알림을 다시 묻는다. 오류:
// 할당과 글 셰이핑의 오류.
Result<InspectorValueCell> MakeAssetNoteCell(const InspectorValueArgs& args,
                                             const SharedPtr<ui::Element>& box,
                                             Delegate<Result<void>()>&& refresh,
                                             Delegate<Text()>&& note) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
