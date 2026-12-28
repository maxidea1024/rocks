#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Localization/Text.h>
#include <VirtualTextureEditor/VirtualTextureVolumeProblem.h>

namespace rocks::editor {

// 범위를 옮기는 버튼들과 지형의 Create Volumes가 함께 쓰는 알림 글이다(Docs/Design/VirtualTexture
// 9.1.1절).

// 볼륨을 맞추지 못한 까닭이다. None은 "Nothing to do."다.
Text VolumeProblemText(VirtualTextureVolumeProblem problem) noexcept;
// 크기를 읽지 못해 범위에서 뺀 메시가 count개라는 글이다.
Text UnreadMeshesText(usize count) noexcept;
// first 다음 줄에 second를 붙인다. first가 무효면 second다.
//
// 사용 예:
//   message = AddTextLine(Move(message), UnreadMeshesText(outcome.unreadMeshes));
Text AddTextLine(Text&& first, Text&& second) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
