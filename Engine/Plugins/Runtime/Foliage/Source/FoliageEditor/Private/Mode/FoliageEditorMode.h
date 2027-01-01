#pragma once

#include "../Tools/FoliageEditNotice.h"
#include "../Tools/FoliageEditPrompter.h"
#include "../Tools/FoliagePackageTypeOpener.h"
#include "../Tools/FoliagePaletteLook.h"
#include "../Tools/FoliageToolCommand.h"
#include "../Tools/FoliageToolKind.h"
#include "../Tools/FoliageToolPreferences.h"
#include "../Tools/FoliageToolSession.h"
#include "FoliageQuestion.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <FoliageTools/Surface/FoliageSurfaceHit.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

class FoliageEditorPanel;
class FoliageEditorWorldService;
class World;

namespace editor {

class EditorModeManager;
class InspectorViewState;
class WorldDocument;

} // namespace editor

namespace ui {

class NotificationItem;

} // namespace ui

// 식생 편집 모드다(Docs/Design/Foliage 11.7절 — UE FEdModeFoliage). viewport 입력을 받아 도구에
// 주고, 붓을 그리고, 하지 못한 까닭을 알림으로 보인다. 무엇을 하는지는 FoliageToolSession이 안다.
//
// - 왼쪽 버튼을 누르고 있는 동안 Tick마다 한 번 찍는다. 누름 하나가 되돌리기 하나다.
// - 닿은 면이 없는 누름은 받지 않는다. 그러면 화면에서 집은 것이 OnPicked로 와서, Select와 Fill이
//   쓰고 붓은 까닭을 알린다.
// - 켜진 동안 밀도 배율을 멈춰 놓은 식생을 모두 보인다.
//
// 등록은 RegisterFoliageEditorMode로 한다. 함수는 셸 UI 스레드에서 EditorModeManager가 부른다.
class FoliageEditorMode final : public editor::EditorMode,
                                private editor::TransactionListener,
                                private FoliageEditPrompter {
public:
    static constexpr StringView Id = "Foliage";
    static constexpr int32 Order = 400;

    // service와 modes는 이 객체보다 오래 산다. ask는 많이 채우거나 지우기 전에 묻는 창이다.
    FoliageEditorMode(FoliageEditorWorldService& service, editor::EditorModeManager& modes,
                      FoliageAsk&& ask) noexcept;
    ~FoliageEditorMode() override;

    // 오류: 열린 레벨이나 에셋 세션이 없으면 NotReady, 도구를 만들지 못하면 그 오류.
    Result<void> Enter(const editor::PanelServices& services) noexcept override;
    void Exit() noexcept override;

    // --- 패널과 명령이 쓰는 것. 모드가 켜진 동안만 부른다.

    FoliageToolSession& Session() noexcept {
        return *session_;
    }
    const FoliageToolSession& Session() const noexcept {
        return *session_;
    }

    // 편집할 수 없는 까닭이다. 편집할 수 있으면 빈 글이다.
    Text BlockText() const noexcept;
    // tool을 고를 수 있는지다. 읽기 전용 레벨에서도 고르는 도구는 쓴다.
    bool CanUse(FoliageToolKind tool) const noexcept;
    bool CanRun(FoliageToolCommand command) const noexcept;
    // 하던 누름을 끝내고 command를 한다. CanRun이 거짓이면 부르지 않는다.
    void Run(FoliageToolCommand command) noexcept;

    // 도구를 바꾼다. 하던 누름은 먼저 끝낸다. 모드를 껐다 켜도 남는다.
    void SetTool(FoliageToolKind tool) noexcept;
    // 팔레트의 보기다. 모드를 끌 때 사용자 설정에 저장한다.
    const FoliagePaletteLook& PaletteLook() const noexcept {
        return look_;
    }
    void SetPaletteLook(const FoliagePaletteLook& look) noexcept;
    // 붓이 types를 다루게 하거나 말게 한다. 모르는 타입은 지나간다.
    void SetTypesEnabled(Span<const AssetId> types, bool isEnabled) noexcept;
    // 고른 식생의 타입을 팔레트에서 고르게 한다. 팔레트가 다음 맞춤에서 한 번 가져간다.
    bool CanReflectSelection() const noexcept;
    void ReflectSelection() noexcept;
    bool TakeReflectRequest() noexcept;
    // question을 from 위에서 묻고, 그러겠다고 답하면 accept를 부른다.
    void Ask(const ui::Element& from, const FoliageQuestion& question,
             Delegate<void()>&& accept) noexcept;
    // 시험이 창 대신 답한다.
    void SetAsk(FoliageAsk&& ask) noexcept {
        ask_ = Move(ask);
    }
    // 하지 못한 까닭을 알린다.
    void Notify(const FoliageEditNotice& notice) noexcept;
    // 에셋이나 팔레트를 밖에서 바꿨다. 패널이 다음 프레임에 맞춘다.
    void RequestUpdate() noexcept;

    // 도구의 값을 바꾼다. 범위 밖의 값은 자른다.
    void SetValues(const FoliageToolValues& values) noexcept;
    // 붓을 notches걸음 키우거나(양수) 줄인다. 붓의 크기를 쓰지 않는 때면 아무 일도 없다.
    void StepBrushSize(float notches) noexcept;
    void StepPaintDensity(int32 step) noexcept;
    void StepEraseDensity(int32 step) noexcept;
    // 붓의 크기와 밀도를 쓰는 때인지다. 하나씩 놓을 때와 붓이 없는 도구에서는 거짓이다.
    bool UsesBrushValues() const noexcept;

    // --- EditorMode

    bool OnKey(editor::EditorViewportView& view,
               const editor::EditorViewportKey& key) noexcept override;
    bool OnPress(editor::EditorViewportView& view,
                 const editor::EditorViewportPointer& pointer) noexcept override;
    void OnDrag(editor::EditorViewportView& view,
                const editor::EditorViewportPointer& pointer) noexcept override;
    void OnRelease(editor::EditorViewportView& view,
                   const editor::EditorViewportPointer& pointer) noexcept override;
    void OnPressLost(editor::EditorViewportView& view) noexcept override;
    bool OnWheel(editor::EditorViewportView& view, const editor::EditorViewportPointer& pointer,
                 float notches) noexcept override;
    void OnHover(editor::EditorViewportView& view,
                 const Optional<editor::EditorViewportPointer>& pointer) noexcept override;
    bool OnMarquee(editor::EditorViewportView& view,
                   const editor::EditorViewportMarquee& marquee) noexcept override;
    bool OnPicked(editor::EditorViewportView& view, const editor::EditorViewportClick& click,
                  const editor::EditorPickedItem& item) noexcept override;
    bool NeedsTick() const noexcept override;
    void Tick(editor::EditorViewportView& view, double seconds) noexcept override;
    bool UsesTransformGizmo() const noexcept override;
    editor::EditorViewportGizmoTarget* GizmoTarget() noexcept override;
    bool AllowsSelection(ObjectHandle actor) const noexcept override;
    editor::EditorModeEditState
    EditCommandState(editor::EditorModeEdit edit) const noexcept override;
    void RunEditCommand(editor::EditorModeEdit edit, const ui::Element& from) noexcept override;
    Result<void> AppendElements(const editor::EditorViewportView& view,
                                editor::SceneViewElements& elements) noexcept override;
    SharedPtr<const ui::CommandList> Commands() const noexcept override;
    bool HasPanel() const noexcept override {
        return true;
    }
    Result<SharedPtr<ui::Element>> MakePanel(const editor::PanelContext& context) noexcept override;
    bool SelfCheck(editor::EditorViewportView& view,
                   const editor::PanelSelfCheckContext& context) noexcept override;

private:
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;
    void AskFill(uint64 count, Delegate<void()>&& accept) noexcept override;

    Result<void> Start(const editor::PanelServices& services) noexcept;
    Result<void> MakeSession(const editor::PanelServices& services) noexcept;
    void Stop() noexcept;
    void BuildCommands(const editor::PanelServices& services) noexcept;
    void ClearActorSelection() noexcept;
    void PauseDensityScaling(bool isPaused) noexcept;
    void SetPickable(bool isPickable) noexcept;

    FoliageToolInput InputOf(const editor::EditorViewportModifiers& held,
                             float pressure = 1.0f) const noexcept;
    bool KeySelection(editor::EditorViewportView& view,
                      const editor::EditorViewportKey& key) noexcept;
    bool FrameSelection(editor::EditorViewportView& view) noexcept;
    void ForgetPointer() noexcept;
    // 포인터를 지나는 광선에서 붓의 자리를 다시 찾는다.
    void RefreshBrush() noexcept;

    FoliageEditorWorldService& service_;
    editor::EditorModeManager& modes_;
    FoliageAsk ask_;
    FoliageToolKind tool_ = FoliageToolKind::Paint;
    FoliagePaletteLook look_;

    // 켜진 동안만 있다.
    const editor::PanelServices* services_ = nullptr;
    World* world_ = nullptr;
    editor::WorldDocument* document_ = nullptr;
    Optional<FoliageToolPreferences> preferences_;
    Optional<FoliagePackageTypeOpener> sources_;
    SharedPtr<FoliageToolSession> session_;
    SharedPtr<ui::CommandList> commands_;
    bool isListening_ = false;
    // 패널에 마지막으로 알린 타입 목록의 번호다(FoliageToolTypes::Revision).
    uint64 shownTypes_ = 0;
    // 세부 정보 행의 펼침이다. 패널을 다시 만들어도 남는다.
    SharedPtr<editor::InspectorViewState> detailsState_;
    // 마지막으로 만든 패널이다. 셸 self-test가 본다.
    WeakPtr<FoliageEditorPanel> panel_;
    // 팔레트가 고른 식생의 타입을 골라야 한다.
    bool isReflecting_ = false;

    // 하나씩 놓는 키(I)를 누르고 있다.
    bool isPlacingKeyDown_ = false;
    // 포인터가 있는 viewport와 그 자리다. 카메라를 끄는 동안과 viewport 밖에서는 없다.
    const editor::EditorViewportView* pointerView_ = nullptr;
    Optional<Vec2d> pointer_;
    Optional<Ray<double>> ray_;
    // 붓이 닿은 자리다.
    Optional<FoliageSurfaceHit> brush_;
    // 물음 창을 띄울 자리다. OnPicked가 도는 동안만 있다.
    const ui::Element* askOrigin_ = nullptr;
    // 마지막 알림이다. 아직 보이면 같은 까닭을 또 쌓지 않는다.
    WeakPtr<ui::NotificationItem> shownNotice_;
    FoliageEditNoticeKind shownKind_ = FoliageEditNoticeKind::EditFailed;
};

// modes에 식생 모드를 등록한다. 토큰을 놓으면 모드가 끝나고 사라진다. 오류는
// EditorModeManager::Register의 것이다.
Result<editor::EditorModeToken> RegisterFoliageEditorMode(editor::EditorModeManager& modes,
                                                          FoliageEditorWorldService& service,
                                                          ModuleLease lease) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
