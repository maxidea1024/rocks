#pragma once

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 에셋도 레벨도 아닌 저장하지 않은 일이다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙" — 예:
// 저장하지 않은 번역). 에디터가 끝나거나 다시 시작하거나 프로젝트를 바꾸기 전에 셸이 Save / Don't
// Save / Cancel을 묻는다. 에셋 창 물음 다음, 레벨 물음 앞에 등록 순서로 하나씩 묻는다.
//
// - owner: 등록한 쪽 이름이다(등록을 놓을 때까지 산다 — 모듈 상수).
// - question: 물을 말이다. 저장할 것이 없으면 빈 Text를 돌려준다(묻지 않는다).
// - save: Save를 누르면 부른다. 실패하면 에디터가 끝나지 않는다. 까닭은 save가 사용자에게 보인다.
// - confirm: 저장이 아니라 그만두어도 되는지 묻는 일이면 그 단추의 글이다(예: 일하는 에이전트의
//   "Stop and Continue"). 단추가 confirm / Cancel 둘이 되고 confirm이 save를 부른다. 비면
//   Save / Don't Save / Cancel이다.
// - title: 창의 제목이다. 비면 "Save Changes"다.
// - lease: 등록한 모듈의 코드 lease다.
//
// Don't Save는 아무 함수도 부르지 않는다. 뒤 물음에서 취소할 수 있으므로 그 일을 버리면 안 된다.
// 두 함수 안에서 등록하거나 토큰을 놓지 않는다. 소유 스레드에서만 부른다.
//
// 사용 예(기능 모듈 Startup):
//   auto token = shell->Extensions().RegisterUnsavedWork(
//       {.owner = "TranslationEditor",
//        .question = Delegate<Text()>::CreateRaw(this, &Module::UnsavedQuestion),
//        .save = Delegate<Result<void>()>::CreateRaw(this, &Module::SaveAll),
//        .lease = context.Lease()});
struct UnsavedWorkExtension {
    StringView owner{};
    Delegate<Text()> question{};
    Delegate<Result<void>()> save{};
    Text confirm{};
    Text title{};
    ModuleLease lease{};
};

} // namespace rocks::editor
