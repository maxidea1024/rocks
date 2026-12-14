#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

class AssetBrowserModel;

// Asset Browser 끌어 놓기 판정이다(Docs/Design/RocksStrata 36장 36.3절 21 — UE
// DragDropHandler::ValidateGenericDragEvent). 끄는 경로마다 옮김(CanMoveItem)·복사(CanCopyItem)를
// 따로 보고, 받음 여부·메뉴 항목(Move Here·Copy Here)·끌기 장식 이유 글을 정한다. 동작 진행 중
// 거부는 화면이 따로 본다.
//
// 사용 예(놓을 곳 판정):
//   AssetBrowserDropVerdict verdict = AssetBrowserDropVerdict::Judge(model, paths, folder);
//   operation.SetVerdict(verdict.accepted ? Accept : Reject, Move(verdict.hint));
//
// 수명: 값이다. hint는 Text 이력(이름은 값 복사)이라 model보다 오래 써도 된다.
struct AssetBrowserDropVerdict {
    // 옮기거나 복사할 수 있는 항목이 하나라도 있는지다(놓기를 받는다).
    bool accepted = false;
    // Move Here를 보일지다(옮길 수 있는 항목이 하나라도 있음).
    bool move = false;
    // Copy Here를 보일지다(복사할 수 있는 항목이 하나라도 있음).
    bool copy = false;
    // 옮기거나 복사할 수 있는 항목 수다(나머지는 놓을 때 건너뛴다).
    usize valid = 0;
    // 끌기 장식 이유 글이다(UE SetToolTip 문구):
    //   - 끄는 항목이 하나이고 그것이 대상이면 "Cannot move or copy a folder onto itself"
    //   - 되는 항목이 없으면 "Cannot move or copy to this folder"
    //   - 아니면 "Move or copy 'Rock'"·"Copy 'Rock'"·"Move 'Rock'"(되는 항목이 여럿이면
    //     "… 'Rock' and 2 others"), 일부만 되면 빈 줄 뒤 "1 item will be ignored as they cannot be
    //     moved or copied"
    Text hint{};

    // paths(끄는 논리 경로 — 보기 순서, 비면 받지 않음)를 targetFolder에 놓는 판정이다. 이름은
    // 첫 경로의 마지막 구성 요소다(UE GetDraggedItems()[0]).
    static AssetBrowserDropVerdict Judge(const AssetBrowserModel& model,
                                         Span<const StringView> paths,
                                         uint32 targetFolder) noexcept;

    // 메뉴 행을 고를 때의 다시 판정이다(36.3절 21 실행 — 메뉴를 연 뒤 바뀐 것, 또는 섞어 끈
    // 항목 가운데 고른 동작이 안 되는 것): paths를 차례대로 copy(Copy Here — CanCopyItem)·아니면
    // Move Here(CanMoveItem)로 targetFolder에 할 수 있으면 allowed에, 아니면 skipped에 둔다(둘 다
    // 먼저 비운다, 원소는 paths를 가리킨다). 모르는 대상이면 모두 skipped다.
    //
    // 사용 예:
    //   (void)AssetBrowserDropVerdict::Filter(model, paths, folder, true, allowed, skipped);
    //   for (StringView path : skipped) { /* Warning·실패 알림 */ }
    //
    // 오류: 할당 실패(그때까지 둔 것은 남는다).
    static Result<void> Filter(const AssetBrowserModel& model, Span<const StringView> paths,
                               uint32 targetFolder, bool copy, Array<StringView>& allowed,
                               Array<StringView>& skipped) noexcept;
};

} // namespace rocks::editor
