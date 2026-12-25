#pragma once

#include "OutlinerAttachCandidate.h"
#include "OutlinerPicker.h"

#include <Core/Delegate.h>
#include <EditorFramework/Style/ClassIconCache.h>

namespace rocks {
class TypeRegistry;
} // namespace rocks

namespace rocks::editor {

class EditorLevelSession;

// Attach To 하위 메뉴의 Actor 선택기다(Docs/Design/RocksStrata 36.3절 19 — UE
// SceneOutlinerModule::CreateActorPicker, LevelEditorContextMenu.cpp FillActorMenu). 줄은
// OutlinerActions::AttachCandidates(열린 레벨, 고른 Actor, 검색 글)의 클래스 아이콘과 보이는
// 이름이고, 고르면 onPicked(그 Actor)다(닫기·부착은 쓰는 쪽 몫). 모양·초점·키는 OutlinerPicker다.
//
// 사용 예(Outliner 문맥 메뉴):
//   auto picker = SharedPtr<OutlinerActorPicker>::TryMake(allocator, allocator, session, types,
//                                                          shaper);
//   if (picker && picker.Value()->Initialize(selected, Move(onPicked))) {
//       menu.AddWidget(Text(), picker.Value());
//   }
//
// 수명: session·types·shaper는 이 객체보다 오래 산다(Outliner 본체가 쥔 것). UI 스레드 전용이다.
class OutlinerActorPicker final : public OutlinerPicker {
    ROCKS_UI_ELEMENT(OutlinerActorPicker, OutlinerPicker)

public:
    // types가 null이면 모든 행이 Actor 아이콘이다(Initialize가 Warning).
    OutlinerActorPicker(Allocator& allocator, EditorLevelSession& session, TypeRegistry* types,
                        SharedPtr<ui::TextShaper> shaper) noexcept;
    ~OutlinerActorPicker() noexcept override;

    // 부품을 만들고 selected(복사한다)로 첫 후보를 모은다. 오류: 빈 selected·묶이지 않은 onPicked
    // InvalidArgument, 나머지는 OutlinerPicker::InitializePicker와 같다.
    Result<void> Initialize(Span<const ObjectHandle> selected,
                            Delegate<void(ObjectHandle)>&& onPicked) noexcept;

    // 지금 후보다(목록 차례).
    Span<const OutlinerAttachCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

protected:
    Result<void> Collect(StringView search, Array<OutlinerPickerEntry>& out) noexcept override;
    void OnPicked(usize index) noexcept override;

private:
    EditorLevelSession& session_;
    TypeRegistry* types_;
    Array<ObjectHandle> selected_;
    Delegate<void(ObjectHandle)> onPicked_{};
    Array<OutlinerAttachCandidate> candidates_;
    ClassIconCache classIcons_;
};

} // namespace rocks::editor
