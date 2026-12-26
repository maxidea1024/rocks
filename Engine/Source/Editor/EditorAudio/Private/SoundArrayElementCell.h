#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

class InspectorValueEditors;

// 배열 원소 칸의 등록 주인 이름이다(InspectorValueEditors::UnregisterOwner).
inline constexpr StringView SoundArrayElementCellOwner = "EditorAudio";

// SoundArrayElementValue 행을 원소 타입이 쓰는 멤버의 칸 하나로 보이게 등록한다(Docs/Design/
// AudioSystem 3.60a.9절). 원소 타입은 노드의 종류(GraphNodeObject::nodeType)가 정한다. 오류:
// InspectorValueEditors::RegisterStruct의 오류.
//
// 사용 예(모듈 Startup·Shutdown):
//   (void)RegisterSoundArrayElementCell(inspector->ValueEditors());
//   ...
//   inspector->ValueEditors().UnregisterOwner(SoundArrayElementCellOwner);
Result<void> RegisterSoundArrayElementCell(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
