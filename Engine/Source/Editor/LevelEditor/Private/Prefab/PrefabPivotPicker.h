#pragma once

#include "../Outliner/OutlinerAttachCandidate.h"
#include "../Outliner/OutlinerPicker.h"

#include <EditorFramework/Style/ClassIconCache.h>

namespace rocks {

class TypeRegistry;

} // namespace rocks

namespace rocks::editor {

class EditorWorldSource;

// prefab의 기준이 될 Actor를 고르는 목록이다(UE SLevelInstancePivotPicker). 편집 중인 레벨의
// Actor를 모두 이름 순으로 보이고, 검색 글이 든 것만 남긴다.
//
// 사용 예(콤보의 메뉴):
//   auto picker = SharedPtr<PrefabPivotPicker>::TryMake(allocator, allocator, source, types,
//   shaper); auto ready = picker.Value()->Initialize(Move(onPicked));
//
// 수명: source, types, shaper는 이 객체보다 오래 산다. UI 스레드 전용이다.
class PrefabPivotPicker final : public OutlinerPicker {
    ROCKS_UI_ELEMENT(PrefabPivotPicker, OutlinerPicker)

public:
    // types가 null이면 모든 줄이 Actor 아이콘이다.
    PrefabPivotPicker(Allocator& allocator, EditorWorldSource& source, TypeRegistry* types,
                      SharedPtr<ui::TextShaper> shaper) noexcept;
    ~PrefabPivotPicker() noexcept override;

    // 오류: 묶이지 않은 onPicked InvalidArgument, 두 번 AlreadyExists, 부품을 만들지 못함.
    Result<void> Initialize(Delegate<void(ObjectHandle)>&& onPicked) noexcept;

protected:
    Result<void> Collect(StringView search, Array<OutlinerPickerEntry>& out) noexcept override;
    void OnPicked(usize index) noexcept override;

private:
    EditorWorldSource& source_;
    TypeRegistry* types_;
    Delegate<void(ObjectHandle)> onPicked_{};
    Array<OutlinerAttachCandidate> candidates_;
    ClassIconCache classIcons_;
};

} // namespace rocks::editor
