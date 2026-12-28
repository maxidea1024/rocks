#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorAssetSession;

// 에셋에서 새 에셋을 만들 때 처음 보이는 폴더와 이름이다. 폴더는 source의 것이고 이름은 source의
// 이름에 suffix를 붙인 것이다. 차 있으면 뒤에 번호를 붙인다. source가 고쳐 저장할 수 없는
// 곳(엔진 콘텐츠)에 있으면 폴더는 /Game이다. 오류: 색인에 없는 source NotFound, 경로 찾기의 오류,
// 할당 실패.
//
// 사용 예(머티리얼의 인스턴스):
//   String folder(allocator);
//   String name(allocator);
//   (void)SuggestAssetPath(session, material, "_Inst", folder, name);   // "M_Rock_Inst"
//   (void)browsing.BeginCreate({.folder = folder.View(), .name = name.View(), ...});
//
// 스레드: 에셋 세션의 소유 스레드 전용이다.
ROCKS_EDITORBACKEND_API Result<void> SuggestAssetPath(EditorAssetSession& session, AssetId source,
                                                      StringView suffix, String& folder,
                                                      String& name) noexcept;

} // namespace rocks::editor
