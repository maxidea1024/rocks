#pragma once

#include <Base/Guid.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class CommandList;
class Element;
struct KeyEvent;
class MenuBuilder;
struct PointerEvent;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendEdits;
class AnimationBlendGrid;
class AnimationBlendSampleCells;
class EditorCommands;

// 블렌드 격자의 표본 명령(Delete, Copy, Cut, Paste)과 오른쪽 메뉴, 두 번 누르기다(Docs/Design/
// AnimationBlend 10.5.2, 10.5.5절 — UE SBlendSpaceGridWidget). 단축키는 격자 화면이 포커스를
// 가졌을 때만 듣는다. 메뉴 항목이 창보다 오래 남을 수 있어 약하게 가리킨다. UI 스레드 전용이다.
//
// 사용 예:
//   auto commands = SharedPtr<AnimationBlendGridCommands>::TryMake(allocator, allocator);
//   (void)commands.Value()->Start({.grid = grid, .edits = &edits, .shell = &shell,
//                                  .platform = platform, .shaper = shaper, .openAsset = ...});
//   ...
//   commands.Value()->Release();   // edits를 놓기 전에
class AnimationBlendGridCommands final : public EnableSharedFromThis<AnimationBlendGridCommands> {
public:
    using AssetHandler = Delegate<void(AssetId)>;

    // grid의 소스는 edits다. edits는 Release까지 산다. shell은 Start 동안만 읽지만 그 셋과
    // 단축키는 이 객체보다 오래 산다. 공용 편집 셋이 없으면 표본의 명령이 없다(Warning).
    struct StartArgs {
        SharedPtr<AnimationBlendGrid> grid{};
        AnimationBlendEdits* edits = nullptr;
        const EditorCommands* shell = nullptr;
        // 클립보드다. 없는 함수의 명령은 꺼진다.
        ui::Platform platform{};
        SharedPtr<ui::TextShaper> shaper{};
        // 표본의 클립을 연다, Asset Browser에서 보인다. 없으면 그 항목이 꺼진다.
        AssetHandler openAsset{};
        AssetHandler browseAsset{};
        // 메뉴 안에서 표본의 값을 고치는 칸과 그 재료다. samples가 없으면 명령만 보인다.
        SharedPtr<AnimationBlendSampleCells> samples{};
        InspectorRowUi rowUi{};
        // 클립보드를 쓰거나 읽지 못한 까닭이다(없어도 된다). 편집의 실패는 edits가 알린다.
        Delegate<void(const Text&)> onNotice{};
    };

    explicit AnimationBlendGridCommands(Allocator& allocator) noexcept;
    ~AnimationBlendGridCommands() noexcept;

    AnimationBlendGridCommands(const AnimationBlendGridCommands&) = delete;
    AnimationBlendGridCommands& operator=(const AnimationBlendGridCommands&) = delete;

    // 화면에 키, 오른쪽 클릭, 두 번 누르기, 메뉴의 처리기를 단다. 오류: grid나 edits, shaper가
    // 없거나 읽기 전용인 화면 InvalidArgument, 두 번 AlreadyExists, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 처리기를 떼고 열린 메뉴를 닫는다. 그 뒤에는 모든 명령이 꺼진다. StartArgs의 처리기 안에서
    // 불러도 된다(창을 닫는 Open Asset).
    void Release() noexcept;

    // command는 공용 편집 명령이다(GenericDeleteCommand 등).
    bool CanRun(Guid command) const noexcept;
    // 꺼진 명령이면 아무것도 하지 않는다. pasteAt은 붙일 축 값이다. 비어 있으면 까닭을 알리고
    // 붙이지 않는다.
    void Run(Guid command, const Optional<Vec2d>& pasteAt) noexcept;

private:
    // 붙일 자리다. 목록마다 다르다.
    enum class PasteSpot : uint8 {
        Pointer,
        Menu,
    };

    Result<SharedPtr<ui::CommandList>> MakeList(PasteSpot spot) noexcept;
    void AttachHandlers() noexcept;
    bool OnKey(const ui::KeyEvent& key) const noexcept;
    void OnRightClick(const ui::PointerEvent& event, const Optional<uint32>& sample) noexcept;
    void OnDoubleClick(const Optional<uint32>& sample) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    void AddAssetEntry(ui::MenuBuilder& menu, TextLiteral label, const AssetHandler& handler,
                       AssetId clip) noexcept;
    // 표본의 값 칸을 메뉴의 맨 위에 더한다. 만들지 못하면 Warning이고 메뉴는 그대로 열린다.
    void AddSampleFields(ui::MenuBuilder& menu, uint32 sample) noexcept;
    bool Copy() noexcept;
    void Remove(StringView title) noexcept;
    void Paste(const Optional<Vec2d>& at) noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // 셋이 없으면 null이다.
    SharedPtr<ui::CommandList> keys_;
    SharedPtr<ui::CommandList> menuCommands_;
    // 메뉴를 연 표본과 축 값이다.
    Optional<uint32> menuSample_;
    Optional<Vec2d> menuValue_;
};

} // namespace rocks::editor
