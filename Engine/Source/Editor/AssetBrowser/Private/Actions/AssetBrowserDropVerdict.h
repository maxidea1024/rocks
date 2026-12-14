#pragma once

#include <Base/Types.h>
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
};

} // namespace rocks::editor
