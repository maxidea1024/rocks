#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorAssetSession;

// source에서 만드는 새 에셋을 둘 폴더와 비어 있는 이름("<원본 이름><suffix>", 차 있으면 뒤에
// 번호)이다(UE IAssetTools::CreateUniqueAssetName). 폴더는 원본의 폴더이고, 고쳐 저장할 수 없는
// 곳(엔진 콘텐츠)의 원본이면 프로젝트 콘텐츠의 뿌리다. folder와 name은 덮어쓴다. 소유 스레드
// 전용이다.
//
// 사용 예(고른 머티리얼의 인스턴스):
//   (void)SuggestDerivedAssetPath(session, material, "_Inst", folder, name);   // "M_Rock_Inst"
//   (void)browsing.BeginCreate({.folder = folder.View(), .name = name.View(), ...});
//
// 오류: 색인에 없는 원본 NotFound, 경로 규칙 위반, 빈 이름을 찾지 못함 AlreadyExists, 할당 실패.
ROCKS_EDITORBACKEND_API Result<void> SuggestDerivedAssetPath(EditorAssetSession& session,
                                                             AssetId source, StringView suffix,
                                                             String& folder, String& name) noexcept;

} // namespace rocks::editor
