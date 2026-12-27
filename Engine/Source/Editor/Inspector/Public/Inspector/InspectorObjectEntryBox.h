#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorEntryStatus.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ObjectHandle.h>
#include <Meta/TypeSchema.h>
#include <UiFramework/Layout/StackPanel.h>

// 공개 에셋 칸이다(Docs/Design/RocksStrata 29장 ST6d 세부 7 ST6d5 — UE SObjectPropertyEntryBox,
// PropertyCustomizationHelpers.h). 필드 행 없이 에셋 문서 객체 참조 하나를 보이고 고른다. 메뉴·글·
// 단추는 필드 행 에셋 칸(33.13절 5)과 같다.
namespace rocks::editor {

class InspectorAssetLine;
class InspectorAssetMenu;

// 공개 에셋 칸 인자다.
// - allowedType: 고를 수 있는 대표 객체 타입이다(파생 포함 — UE AllowedClass). 0이면 모든 타입이다.
// - current: 지금 값 getter다(null 값 = None). 글은 필드 행 객체 참조 칸과 같다: handle의 에셋이
//   색인에 없거나 handle이 편집 패키지 밖이면 "Missing Asset", 대표 객체가 아닌 하위 객체면 선택기
//   처음 고름이 없다.
// - onChanged: 새 값 콜백이다(UE OnObjectChanged). 고른 에셋은 칸이 열어서 대표 객체 handle로
//   넘긴다. 지금 값과 같으면 부르지 않는다. 에셋 열기가 실패하면 Warning만 남기고 부르지 않는다.
// - allowClear: 거짓이면 Clear 항목이 없다(UE AllowClear).
// - enabled: 켜짐 getter다(비면 참). 꺼지면 콤보·Use Selected를 끄고 Browse는 둔다(Refresh 때).
//   쓰기는 늘 getter를 다시 묻는다 — 꺼졌으면 Warning만 남기고 onChanged를 부르지 않는다.
// - customContent: 칸 아래 줄 요소다(UE CustomContentSlot — 없으면 줄 없음). 칸 폭을 다 쓴다.
// - accepts: 고를 수 있는 에셋을 타입보다 더 좁힌다(비면 모두). InspectorAssetEntryArgs와 같다.
// - status: current로 말할 수 없는 상태다(비면 늘 Value). InspectorEntryStatus를 본다.
struct InspectorObjectEntryArgs {
    TypeId allowedType{};
    Delegate<ObjectHandle()> current{};
    Delegate<void(ObjectHandle)> onChanged{};
    bool allowClear = true;
    Delegate<bool()> enabled{};
    SharedPtr<ui::Element> customContent{};
    Delegate<bool(AssetId)> accepts{};
    Delegate<InspectorEntryStatus()> status{};
};

// 공개 에셋 칸 요소다(위: 에셋 칸 줄, 아래: customContent). 값은 칸이 모른다 — 배치 주인이 자기
// 문서 구독에서 Refresh를 불러 글·켜짐을 다시 맞춘다(사용자 정의 행 값과 같다, 29장 ST6d4).
// ui.assets에 썸네일 서비스가 있으면 썸네일도 보인다(52.4절 10).
//
// 사용 예(Material Slots 행 값 칸 — MeshEditor 8.3절):
//   auto box = InspectorObjectEntryBox::Make(
//       allocator, layout.RowUi(),
//       {.allowedType = GeneratedType<MaterialBase>::Id(),
//        .current = Delegate<ObjectHandle()>::CreateLambda([this, slot]() noexcept {
//            return SlotMaterial(slot); }),
//        .onChanged = Delegate<void(ObjectHandle)>::CreateLambda(
//            [this, slot](ObjectHandle material) noexcept { SetSlotMaterial(slot, material); }),
//        .allowClear = false,
//        .customContent = slotLine});
//
// 수명: ui.shaper는 사본으로 쥔다. ui.assets의 세션·브라우저·종류 등록부와 delegate가 잡은 상태는
// 이 요소보다 오래 산다(배치 주인 몫). UI 스레드 전용이다.
class ROCKS_INSPECTOR_API InspectorObjectEntryBox final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(InspectorObjectEntryBox, ui::StackPanel)

public:
    explicit InspectorObjectEntryBox(Allocator& allocator) noexcept;
    ~InspectorObjectEntryBox() noexcept override;

    // 칸을 만든다. allocator는 요소·메뉴 할당기다(행 공장이 받은 격자 allocator). 오류: current·
    // onChanged가 묶이지 않음·ui.shaper 없음 InvalidArgument, allowedType 조회 오류(세션이 열려
    // 있을 때 — 등록되지 않은 id), 할당·줄 짓기 실패.
    static Result<SharedPtr<InspectorObjectEntryBox>>
    Make(Allocator& allocator, const InspectorRowUi& ui, InspectorObjectEntryArgs&& args) noexcept;

    // getter로 글·켜짐(콤보·Use Selected·Browse)을 다시 맞춘다. 오류: 짓지 않은 칸 NotReady, 글
    // 셰이핑 오류.
    Result<void> Refresh() noexcept;

    // 칸의 메뉴 상태다(시험·배치 주인의 동작 호출 — Pick·Clear·Copy 등).
    const SharedPtr<InspectorAssetMenu>& Menu() const noexcept {
        return menu_;
    }

private:
    SharedPtr<InspectorAssetMenu> menu_;
    SharedPtr<InspectorAssetLine> line_;
};

} // namespace rocks::editor
