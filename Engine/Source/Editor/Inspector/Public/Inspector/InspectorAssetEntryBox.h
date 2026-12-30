#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorEntryStatus.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiFramework/Layout/StackPanel.h>

// 에셋 id 하나를 보이고 고르는 공개 칸이다(Docs/Design/RocksStrata 29장 ST6d 세부 7).
// 메뉴·글·단추는 InspectorObjectEntryBox와 같다. 그 칸은 고른 에셋을 열어 객체로 주고, 이 칸은 id만
// 주어 아무것도 열지 않는다. 에셋을 id로 적는 문서(그래프 핀 값 등)에 쓴다. rowUi.assets에 썸네일
// 서비스가 있으면 썸네일도 보인다(52.4절 10).
namespace rocks::editor {

class InspectorAssetLine;
class InspectorAssetMenu;

// 칸의 인자다.
// - allowedType: 고를 수 있는 대표 객체 타입이다(파생 포함). 0이면 모든 타입이다.
// - current: 지금 값이다(null은 None). 색인에 없는 id는 "Missing Asset"으로 보인다.
// - onChanged: 사용자가 고른 id다(null은 비우기). 지금 값과 같거나 타입이 맞지 않으면 부르지
// 않는다.
// - allowClear: 거짓이면 Clear 항목이 없다.
// - enabled: 켜짐이다(비면 참). 거짓이면 콤보와 Use Selected가 꺼지고 찾아가기는 남는다.
// - accepts: 고를 수 있는 에셋을 타입보다 더 좁힌다(비면 모두). 목록을 열 때 에셋마다 묻고, 고르기·
// 붙여 넣기·끌어 놓기도 같은 조건을 따른다. 이미 든 값에는 묻지 않는다.
// - status: current로 말할 수 없는 상태다(비면 늘 Value). InspectorEntryStatus를 본다.
// - fallback: current가 null일 때 대신 쓰이는 에셋이다(비면 없음). "None" 자리에 그 이름을 흐리게
// 보인다. 값이 아니므로 비우기·복사·찾아가기는 None과 같다.
struct InspectorAssetEntryArgs {
    TypeId allowedType{};
    Delegate<AssetId()> current{};
    Delegate<void(AssetId)> onChanged{};
    bool allowClear = true;
    Delegate<bool()> enabled{};
    Delegate<bool(AssetId)> accepts{};
    Delegate<InspectorEntryStatus()> status{};
    Delegate<AssetId()> fallback{};
};

// 값은 칸이 모른다. 값이나 켜짐이 바뀌면 주인이 Refresh를 부른다.
//
// 사용 예:
//   auto box = InspectorAssetEntryBox::Make(
//       allocator, rowUi,
//       {.allowedType = ObjectTypeIdOf<SoundClip>(),
//        .current = Delegate<AssetId()>::CreateLambda([this]() noexcept { return clip_; }),
//        .onChanged = Delegate<void(AssetId)>::CreateLambda(
//            [this](AssetId clip) noexcept { SetClip(clip); })});
//
// 수명: rowUi.assets가 가리키는 것과 delegate가 잡은 상태는 이 요소보다 오래 산다. UI 스레드
// 전용이다.
class ROCKS_INSPECTOR_API InspectorAssetEntryBox final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(InspectorAssetEntryBox, ui::StackPanel)

public:
    explicit InspectorAssetEntryBox(Allocator& allocator) noexcept;
    ~InspectorAssetEntryBox() noexcept override;

    // 칸을 만든다. 오류: current·onChanged가 묶이지 않음·ui.shaper 없음 InvalidArgument, 세션이
    // 열려 있는데 등록되지 않은 allowedType이면 그 조회 오류, 할당·줄 짓기 실패.
    static Result<SharedPtr<InspectorAssetEntryBox>>
    Make(Allocator& allocator, const InspectorRowUi& ui, InspectorAssetEntryArgs&& args) noexcept;

    // 글과 켜짐을 지금 값으로 다시 맞춘다. 오류: 짓지 않은 칸 NotReady, 글 셰이핑 오류.
    Result<void> Refresh() noexcept;

    // 칸의 메뉴 상태다(시험이 Pick·Clear·Copy를 부른다).
    const SharedPtr<InspectorAssetMenu>& Menu() const noexcept {
        return menu_;
    }

private:
    SharedPtr<InspectorAssetMenu> menu_;
    SharedPtr<InspectorAssetLine> line_;
};

} // namespace rocks::editor
