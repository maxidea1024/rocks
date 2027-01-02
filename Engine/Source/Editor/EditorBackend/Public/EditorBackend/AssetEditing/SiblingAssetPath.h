#pragma once

#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class EditorAssetSession;

// 다른 에셋 옆에 만들 새 에셋의 이름이다(SuggestSiblingAssetPath). 문자열은 부르는 동안만 빌린다.
struct SiblingAssetName {
    // 이름의 앞부분이다. 비면 옆 에셋의 이름이다.
    StringView stem{};
    StringView suffix{};
    // stem이 비었을 때 옆 에셋의 이름이 이 글로 시작하면 그 글을 뺀다. 예: "SK_".
    StringView removedPrefix{};
    // 모두의 앞에 붙인다. 예: "IK_".
    StringView prefix{};
};

// source 에셋 옆에 만들 새 에셋의 폴더(folder)와 빈 이름(out)이다. 경로 대화상자의 처음 값으로
// 쓴다. source가 고쳐 저장할 수 없는 콘텐츠(엔진)에 있으면 폴더는 `/Game`이다. 이름은
// prefix, stem, suffix를 이은 것에서 시작해 복제 이름 규칙으로 비어 있는 것을 찾는다. 만들지는
// 않는다. folder와 out은 덮어쓴다.
//
// 오류: 없는 에셋 NotFound, 세션이 열리지 않음 InvalidArgument, 경로로 쓸 수 없는 이름은
// FindFreePath의 오류, 할당 실패.
//
// 사용 예:
//   String folder(allocator);
//   String name(allocator);
//   (void)SuggestSiblingAssetPath(session, rock, {.suffix = "_Inst"}, folder, name);
//   // "/Game/Rocks", "M_Rock_Inst"
ROCKS_EDITORBACKEND_API Result<void> SuggestSiblingAssetPath(EditorAssetSession& session,
                                                             AssetId source,
                                                             const SiblingAssetName& name,
                                                             String& folder, String& out) noexcept;

} // namespace rocks::editor
