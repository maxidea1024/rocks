#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class Button;
class CheckBox;
class ComboButton;
class EditableTextBox;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class InspectorObjectEntryBox;

// 섹션에서 천이나 천 LOD를 만드는 설정 판이다(Docs/Design/MeshEditor 13.6절 4 — UE
// SCreateClothingSettingsPanel). 섹션 메뉴의 하위 메뉴 안에 놓는다. 고른 값만 갖고 메시는 바꾸지
// 않는다. Create를 누르면 onCreate가 값을 받는다.
//
// - 새 천: Asset Name, Remove From Mesh, Physics Asset. Create는 늘 켜져 있다.
// - 천 LOD: Target Asset, Target LOD, Remap Parameters, Remove From Mesh. 대상을 둘 다 고르기
// 전에는 Create가 꺼진다.
//   대상 천을 바꾸면 대상 LOD를 비운다.
//
// 사용 예:
//   ClothCreatePanel::Args args(allocator);
//   args.ui = rowUi;
//   args.physicsAsset = meshPhysicsAsset;
//   (void)args.name.TryAssign("Body_Clothing");
//   args.onCreate = Delegate<void(const ClothCreatePanel::Choice&)>::CreateLambda(...);
//   auto panel = ClothCreatePanel::Make(allocator, Move(args));
//   menu.AddWidget(Text(), panel.Value());
//
// 소유 스레드 전용이다.
class ClothCreatePanel final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(ClothCreatePanel, ui::StackPanel)

public:
    enum class Kind : uint8 {
        // 새 천이다.
        Cloth,
        // 있는 천의 LOD를 더하거나 바꾼다.
        Lod,
    };

    // 대상으로 고를 수 있는 천이다. 차례는 메시의 천 번호다.
    struct Target {
        Text name;
        uint32 lodCount = 0;
    };

    // 고른 값이다. name은 부르는 동안만 유효하다. 쓰지 않는 칸은 기본값이다.
    struct Choice {
        StringView name{};
        ObjectHandle physicsAsset{};
        bool removeFromMesh = false;
        uint32 cloth = 0;
        // 천의 LOD 수와 같으면 끝에 더하기다.
        uint32 clothLod = 0;
        // 앞 LOD의 마스크를 옮겨 온다.
        bool remapMasks = false;
    };

    struct Args {
        explicit Args(Allocator& allocator) noexcept : name(allocator), targets(allocator) {
        }

        Kind kind = Kind::Cloth;
        // 셰이퍼와 에셋 문맥이다. 에셋 문맥이 가리키는 것은 판보다 오래 산다.
        InspectorRowUi ui{};
        // 처음 이름과 처음 physics asset이다(Cloth).
        String name;
        ObjectHandle physicsAsset{};
        // 메시의 천이다(Lod).
        Array<Target> targets;
        // 부르는 동안 판을 화면에서 떼어도 된다(메뉴 닫기).
        Delegate<void(const Choice&)> onCreate{};
    };

    explicit ClothCreatePanel(Allocator& allocator) noexcept;
    ~ClothCreatePanel() noexcept override;

    // 판을 만든다. 오류: 셰이퍼나 onCreate가 없음 InvalidArgument, 할당·셰이핑의 오류.
    static Result<SharedPtr<ClothCreatePanel>> Make(Allocator& allocator, Args&& args) noexcept;

    // 대상을 고른다. 다른 천이면 대상 LOD를 비운다. 범위를 벗어난 번호는 무시한다.
    void SelectTarget(uint32 cloth) noexcept;
    // 대상 LOD를 고른다. 대상 천을 고르기 전이거나 천의 LOD 수보다 큰 번호는 무시한다.
    void SelectTargetLod(uint32 clothLod) noexcept;
    bool CanCreate() const noexcept;
    // 값을 onCreate에 넘긴다(Create 단추). 만들 수 없으면 아무것도 하지 않는다.
    void Create() noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;

    // 시험과 자체 점검이 보는 칸이다(그 판에 없으면 null).
    ui::EditableTextBox* NameBox() const noexcept;
    ui::CheckBox* RemoveFromMesh() const noexcept;
    InspectorObjectEntryBox* PhysicsAsset() const noexcept;
    ui::ComboButton* TargetCombo() const noexcept;
    ui::ComboButton* LodCombo() const noexcept;
    ui::CheckBox* RemapParameters() const noexcept;
    ui::Button* CreateButton() const noexcept;

private:
    Result<void> Build() noexcept;
    Result<void> AddHeading(const Text& text) noexcept;
    Result<void> AddTargetRows() noexcept;
    Result<void> AddNameRow() noexcept;
    // 이름이 text인 체크 칸 하나를 더하고 box에 둔다.
    Result<void> AddCheckRow(const Text& text, const Text& toolTip,
                             SharedPtr<ui::CheckBox>& box) noexcept;
    Result<void> AddPhysicsRow() noexcept;
    Result<void> AddCreateRow() noexcept;
    Result<SharedPtr<ui::ComboButton>>
    MakeCombo(const Text& text, SharedPtr<ui::TextLabel>& label,
              Result<SharedPtr<ui::Element>> (ClothCreatePanel::*makeMenu)() noexcept) noexcept;
    Result<SharedPtr<ui::Element>> MakeTargetMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeLodMenu() noexcept;
    // 콤보 글과 켜짐, Create의 켜짐과 도움말을 지금 값에 맞춘다.
    void Sync() noexcept;
    Text CreateToolTip() const noexcept;

    Allocator& allocator_;
    Args args_;
    Optional<uint32> target_;
    Optional<uint32> targetLod_;
    SharedPtr<ui::EditableTextBox> name_;
    SharedPtr<ui::CheckBox> remove_;
    SharedPtr<InspectorObjectEntryBox> physics_;
    SharedPtr<ui::ComboButton> targetCombo_;
    SharedPtr<ui::TextLabel> targetText_;
    SharedPtr<ui::ComboButton> lodCombo_;
    SharedPtr<ui::TextLabel> lodText_;
    SharedPtr<ui::CheckBox> remap_;
    SharedPtr<ui::Button> create_;
};

} // namespace rocks::editor
