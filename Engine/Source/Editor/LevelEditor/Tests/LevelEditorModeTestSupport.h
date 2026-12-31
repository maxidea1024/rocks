#pragma once

#include "LevelViewportTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorViewport/EditorViewportGizmoTarget.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeDesc.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Layout/Frame.h>

// 레벨 편집기의 편집 모드 시험이 함께 쓰는 모드다(Docs/Design/RocksStrata/51-EditorModes.ko.md
// 51.9절).
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_viewport_test {

inline constexpr TextLiteral ScriptModeName = Loc("LevelEditorModeTests.Name", "Test");
inline constexpr uint64 ScriptModeCommandDomain = 0x4C45564D4F444553ull;

// 시험 모드의 답과 기록이다(모드보다 오래 산다). 사건은 한 글자씩 쌓는다: 켬 E, 끝 X, 키 누름 K,
// 화면 만들기 U, 키 뗌 k, 누름 P, 끌기 D, 뗌 R, 누름 잃음 L, hover H, hover 끝 h, 클릭 C, 맞은 것
// O, 사각형 M, 휠 W, 편집 명령 Z, Tick T.
struct ModeScript {
    explicit ModeScript(Allocator& allocator) noexcept : events(allocator) {
    }

    void Add(char event) noexcept {
        CHECK(events.TryPushBack(event));
    }

    // 쌓인 사건이 expected와 같은지 보고 비운다.
    bool Take(StringView expected) noexcept {
        const bool isSame = StringView(events.Data(), events.Size()) == expected;
        events.Clear();
        return isSame;
    }

    Array<char> events;
    bool takesKey = false;
    bool takesPress = false;
    bool takesClick = false;
    bool takesPicked = false;
    bool takesWheel = false;
    // 마지막으로 온 휠의 칸 수다.
    float notches = 0.0f;
    // 마지막으로 온 맞은 컴포넌트다.
    ObjectHandle picked;
    bool needsTick = false;
    // 표시를 낸 횟수다.
    int32 drawn = 0;
    bool usesTransformGizmo = true;
    bool allowsSelection = true;
    EditorModeEditState editState = EditorModeEditState::Skip;
    // 마지막 편집 명령을 낸 요소다(같은지 볼 때만 쓴다).
    const ui::Element* editFrom = nullptr;
    EditorViewportGizmoTarget* target = nullptr;
    SharedPtr<const ui::CommandList> commands;
    // 마지막으로 온 hover 자리다.
    Vec2d hovered;
    // 고를 수 있는지 마지막으로 물은 대상이다.
    ObjectHandle asked;
    // OnPress 안에서 켤 모드다(비면 켜지 않는다).
    EditorModeManager* modes = nullptr;
    StringView switchTo;
    // 화면이 있는 모드인지와 화면 만들기의 오류(None이면 만든다)다.
    bool hasPanel = false;
    ErrorCode panelError = ErrorCode::None;
    // 마지막으로 만든 화면이다.
    WeakPtr<ui::Element> panel;
};

class ScriptedMode final : public EditorMode {
public:
    explicit ScriptedMode(ModeScript& script) noexcept : script_(script) {
    }

    Result<void> Enter(const PanelServices&) noexcept override {
        script_.Add('E');
        return Result<void>::Success();
    }

    void Exit() noexcept override {
        script_.Add('X');
    }

    bool OnKey(EditorViewportView&, const EditorViewportKey& key) noexcept override {
        script_.Add(key.down ? 'K' : 'k');
        return script_.takesKey;
    }

    bool OnPress(EditorViewportView&, const EditorViewportPointer&) noexcept override {
        script_.Add('P');
        if (script_.modes != nullptr) {
            CHECK(script_.modes->Activate(script_.switchTo));
        }

        return script_.takesPress;
    }

    void OnDrag(EditorViewportView&, const EditorViewportPointer&) noexcept override {
        script_.Add('D');
    }

    void OnRelease(EditorViewportView&, const EditorViewportPointer&) noexcept override {
        script_.Add('R');
    }

    void OnPressLost(EditorViewportView&) noexcept override {
        script_.Add('L');
    }

    bool OnWheel(EditorViewportView&, const EditorViewportPointer&,
                 float notches) noexcept override {
        script_.Add('W');
        script_.notches = notches;
        return script_.takesWheel;
    }

    void OnHover(EditorViewportView&,
                 const Optional<EditorViewportPointer>& pointer) noexcept override {
        script_.Add(pointer ? 'H' : 'h');
        script_.hovered = pointer ? pointer->pixel : Vec2d();
    }

    bool OnClick(EditorViewportView&, const EditorViewportClick&) noexcept override {
        script_.Add('C');
        return script_.takesClick;
    }

    bool OnPicked(EditorViewportView&, const EditorViewportClick&,
                  const EditorPickedItem& item) noexcept override {
        script_.Add('O');
        script_.picked = item.component;
        return script_.takesPicked;
    }

    bool OnMarquee(EditorViewportView&, const EditorViewportMarquee&) noexcept override {
        script_.Add('M');
        return script_.takesClick;
    }

    Result<void> AppendElements(const EditorViewportView&, SceneViewElements&) noexcept override {
        ++script_.drawn;
        return Result<void>::Success();
    }

    bool NeedsTick() const noexcept override {
        return script_.needsTick;
    }

    void Tick(EditorViewportView&, double) noexcept override {
        script_.Add('T');
    }

    bool UsesTransformGizmo() const noexcept override {
        return script_.usesTransformGizmo;
    }

    EditorViewportGizmoTarget* GizmoTarget() noexcept override {
        return script_.target;
    }

    bool AllowsSelection(ObjectHandle actor) const noexcept override {
        script_.asked = actor;
        return script_.allowsSelection;
    }

    EditorModeEditState EditCommandState(EditorModeEdit) const noexcept override {
        return script_.editState;
    }

    void RunEditCommand(EditorModeEdit, const ui::Element& from) noexcept override {
        script_.Add('Z');
        script_.editFrom = &from;
    }

    SharedPtr<const ui::CommandList> Commands() const noexcept override {
        return script_.commands;
    }

    bool HasPanel() const noexcept override {
        return script_.hasPanel;
    }

    Result<SharedPtr<ui::Element>> MakePanel(const PanelContext& context) noexcept override {
        using Made = Result<SharedPtr<ui::Element>>;
        script_.Add('U');
        if (script_.panelError != ErrorCode::None) {
            return Made::Failure(script_.panelError);
        }

        auto frame = SharedPtr<ui::Frame>::TryMake(context.allocator, context.allocator);
        if (!frame) {
            return Made::Failure(frame.Error());
        }

        const SharedPtr<ui::Element> panel = frame.Value();
        script_.panel = panel;
        return Made::Success(panel);
    }

private:
    ModeScript& script_;
};

// script를 따르는 모드를 등록한다. command는 모드마다 다르다.
inline Result<EditorModeToken> RegisterScriptedMode(EditorModeManager& modes, ModeScript& script,
                                                    StringView id, uint64 command) noexcept {
    ModeScript* target = &script;
    return modes.Register(
        {.id = id,
         .displayName = Text(ScriptModeName),
         .command = Guid{ScriptModeCommandDomain, command},
         .make = Delegate<Result<UniquePtr<EditorMode>>(Allocator&)>::CreateLambda(
             [target](Allocator& allocator) noexcept -> Result<UniquePtr<EditorMode>> {
                 auto made = UniquePtr<ScriptedMode>::TryMake(allocator, *target);
                 return made ? Result<UniquePtr<EditorMode>>::Success(Move(made.Value()))
                             : Result<UniquePtr<EditorMode>>::Failure(made.Error());
             })});
}

// 빈 셸 재료를 준다(시험 모드는 쓰지 않는다).
inline void ProvideModeServices(EditorModeManager& modes) noexcept {
    static const PanelServices services;
    modes.SetServices(Delegate<const PanelServices*()>::CreateLambda(
        []() noexcept -> const PanelServices* { return &services; }));
}

} // namespace rocks::level_viewport_test

#endif
