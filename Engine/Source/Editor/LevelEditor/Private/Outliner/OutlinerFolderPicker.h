#pragma once

#include "OutlinerFolderCandidate.h"
#include "OutlinerPicker.h"

#include <Core/Delegate.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class OutlinerModel;

// Move To 하위 메뉴의 폴더 선택기다(Docs/Design/RocksStrata 46.5절 — UE
// SSceneOutliner::FillFoldersSubMenu·CreateFolderPickerMode). 줄은 고른 것을 옮길 수 있는 폴더의
// 경로이고(OutlinerFolderActions::MoveCandidates), 고르면 onPicked(그 폴더)다(닫기·옮기기는 쓰는
// 쪽 몫). 모양·초점·키는 OutlinerPicker다.
//
// 사용 예(Outliner 문맥 메뉴):
//   auto picker = SharedPtr<OutlinerFolderPicker>::TryMake(allocator, allocator, model, shaper);
//   if (picker && picker.Value()->Initialize(folders, Move(onPicked))) {
//       menu.AddWidget(Text(), picker.Value());
//   }
//
// 수명: model·shaper는 이 객체보다 오래 산다(Outliner 본체가 쥔 것). UI 스레드 전용이다.
class OutlinerFolderPicker final : public OutlinerPicker {
    ROCKS_UI_ELEMENT(OutlinerFolderPicker, OutlinerPicker)

public:
    OutlinerFolderPicker(Allocator& allocator, const OutlinerModel& model,
                         SharedPtr<ui::TextShaper> shaper) noexcept;
    ~OutlinerFolderPicker() noexcept override;

    // 부품을 만들고 첫 후보를 모은다. moved는 옮길 폴더다(복사한다 — 그 폴더와 하위 폴더는 후보에서
    // 빠진다, 비어도 된다). 오류: 묶이지 않은 onPicked InvalidArgument, 나머지는
    // OutlinerPicker::InitializePicker와 같다.
    Result<void> Initialize(Span<const Guid> moved,
                            Delegate<void(const Guid&)>&& onPicked) noexcept;

    // 지금 후보다(목록 차례).
    Span<const OutlinerFolderCandidate> Candidates() const noexcept {
        return candidates_.View();
    }

protected:
    Result<void> Collect(StringView search, Array<OutlinerPickerEntry>& out) noexcept override;
    void OnPicked(usize index) noexcept override;

private:
    const OutlinerModel& model_;
    Array<Guid> moved_;
    Delegate<void(const Guid&)> onPicked_{};
    Array<OutlinerFolderCandidate> candidates_;
};

} // namespace rocks::editor
