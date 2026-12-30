#pragma once

#include "AssetBrowserAdvancedCopyReview.h"
#include "AssetBrowserDeleteChoice.h"
#include "AssetBrowserDeletePrompt.h"
#include "AssetBrowserFailure.h"
#include "AssetBrowserFolderDeletePrompt.h"
#include "AssetBrowserImportAnswer.h"
#include "AssetBrowserImportConflict.h"
#include "AssetBrowserImportFailureList.h"
#include "AssetBrowserImportOptionsAnswer.h"
#include "AssetBrowserImportOptionsQuestion.h"

#include <Core/Delegate.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// Asset Browser 동작이 사용자에게 묻는 곳이다(Docs/Design/RocksStrata 22.5절 ST8a5b 1). 화면은
// ToolElements 대화상자로(AssetBrowserDialogPrompter), 시험은 바로 답하는 가짜로 구현한다. 물음은
// 콜백으로 답한다(모달이지만 비동기 — 콜백은 한 번 부른다, 창이 닫혀도 Cancel·아니오로).
//
// 수명: 동작(AssetBrowserActions)보다 오래 산다. 콜백은 동작이 수명 표지로 감싼다(동작이 사라진
// 뒤 답해도 아무것도 하지 않는다).
class AssetBrowserPrompter {
public:
    using DeleteCallback = Delegate<void(AssetBrowserDeleteChoice)>;
    using ConfirmCallback = Delegate<void(bool)>;
    using ImportConflictCallback = Delegate<void(AssetBrowserImportAnswer)>;
    using ImportOptionsCallback = Delegate<void(AssetBrowserImportOptionsAnswer)>;
    // Advanced Copy 보고 답이다: ok(OK면 참), find·replace(상대 대상 바꾸기 글 — 콜백 동안만 산다).
    using AdvancedCopyCallback = Delegate<void(bool, StringView, StringView)>;

    virtual ~AssetBrowserPrompter() noexcept = default;

    // 삭제를 확인한다(prompt.RequiresForce()면 Force Delete·Cancel, 아니면 Delete·Cancel).
    virtual void ConfirmDelete(const AssetBrowserDeletePrompt& prompt,
                               DeleteCallback&& onAnswer) noexcept = 0;
    // 저장하지 않은 편집 dirtyCount개를 버리고 계속할지 묻는다(예면 참).
    virtual void ConfirmDiscard(usize dirtyCount, ConfirmCallback&& onAnswer) noexcept = 0;
    // 에셋이 든 폴더 삭제를 묻는다(36장 36.3절 12 — YesNo, 예면 참). 이어 에셋 삭제 확인을 따로
    // 묻는다(ConfirmDelete — UE와 같은 물음 둘).
    virtual void ConfirmDeleteFolders(const AssetBrowserFolderDeletePrompt& prompt,
                                      ConfirmCallback&& onAnswer) noexcept = 0;
    // 실패를 알린다(답 없음 — 로그 Warning은 동작이 남긴다).
    virtual void ShowFailure(const AssetBrowserFailure& failure) noexcept = 0;
    // 임포트 대상에 색인 에셋이 있을 때 어떻게 할지 묻는다(23장 STD53 — 창이 닫히면 Cancel).
    virtual void ResolveImportConflict(const AssetBrowserImportConflict& conflict,
                                       ImportConflictCallback&& onAnswer) noexcept = 0;
    // 가져오기 전에 무엇을 고를지 묻는다(23.10절 — 임포트 창, UE SOpenVDBImportWindow). 고른
    // 후보는 question.options에 쓴다. 창이 닫히면 Cancel이고, 열지 못해도 Warning과 Cancel이다.
    // question.canApplyToAll이면 나머지 파일에도 같은 답을 쓸지 함께 묻는다.
    virtual void ChooseImportOptions(const AssetBrowserImportOptionsQuestion& question,
                                     ImportOptionsCallback&& onAnswer) noexcept = 0;
    // 임포트·재임포트 실패 줄들을 한 번에 알린다(23장 STD56 — 답 없음, 줄마다 로그 Warning은
    // 동작이 남긴다).
    virtual void ShowImportFailures(const AssetBrowserImportFailureList& list) noexcept = 0;
    // Advanced Copy 보고 대화상자를 연다(36장 36.3절 23 — UE SAdvancedCopyReportDialog): 계획 행을
    // 보이고 고름·Generate Dependencies·Find/Replace를 받아 OK·Cancel로 답한다(창이 닫히면
    // Cancel). 대화상자를 열지 못하면 Warning과 Cancel 답이다.
    virtual void ReviewAdvancedCopy(const AssetBrowserAdvancedCopyReview& review,
                                    AdvancedCopyCallback&& onAnswer) noexcept = 0;
};

} // namespace rocks::editor
