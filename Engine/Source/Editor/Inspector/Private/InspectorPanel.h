#pragma once

#include "ComponentTree/ComponentTreeHost.h"
#include "InspectorPanelShell.h"
#include "InspectorPreferencesUse.h"
#include "PlacedPrefabGate.h"

#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorViewState.h>
#include <Localization/Loc.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ActionButton;
class Splitter;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 레벨이 없을 때 레벨 패널(Inspector·World Settings)이 보이는 글이다(29.4절 9 — Outliner 빈 글과
// 같은 글).
inline constexpr TextLiteral InspectorNoLevelText = Loc("Inspector.NoLevel", "No level is open");

class ComponentTreeView;
class EditDocument;
class EditorLevelSession;
class EditorWorldSource;
class InspectorClassLayouts;
class InspectorValueEditors;
class InspectorView;
class WorldDocument;
struct ComponentCatalogEntry;
struct PanelSelfCheckContext;

// 셸 Inspector 패널 내용이다(Docs/Design/RocksStrata 29장 STD107 — UE Details 탭). 보는 World
// 문서의 선택을 InspectorView에 넘긴다: 레벨이 없으면 "No level is open"(Outliner와 같은 글),
// 선택이 없으면 보기의 대상 없음 안내다. World가 바뀌면 새 문서의 선택을 구독하고 다시
// 묶는다. 쓰기는 그 World의 편집 명령이다. 보기는 잠글 수 있고(잠기면 선택을 따르지 않는다 — 29장
// ST6d3a) 탭(Inspector·Inspector 2–4)마다 패널 하나다(viewId는 탭 패널 ID, state는 그 탭 기억 —
// ST6d3b).
//
// Actor가 정확히 하나면 이름 줄과 속성 사이에 컴포넌트 트리를 둔다(47장 STD293 — UE SActorDetails:
// 이름 줄, 세로 splitter의 트리와 속성). 속성 대상은 고른 컴포넌트들이고 없으면 Actor다. 트리에서
// 고르면 편집기 선택이 `[Actor, 컴포넌트…]`로 바뀐다. 잠긴 탭의 트리는 자기 속성만 바꾼다. 이름
// 줄의 "Add" 단추로 컴포넌트를 더하고, 트리에서 이름 바꾸기·지우기·부착을 한다(47.6절 — 이 패널이
// 트리의 편집 host다).
class InspectorPanel final : public ui::Element,
                             private EditorWorldSourceListener,
                             private SelectionListener,
                             private DocumentListener,
                             private ComponentTreeHost {
    ROCKS_UI_ELEMENT(InspectorPanel, ui::Element)

public:
    // session은 편집 레벨이다(self-test가 레벨을 연다). worldSource는 보이고 고칠 World다(54장
    // STD371 — 편집 레벨이면 session과 같다). 둘 다 이 패널보다 오래 산다.
    InspectorPanel(Allocator& allocator, EditorLevelSession& session,
                   EditorWorldSource& worldSource, SharedPtr<ui::TextShaper> shaper,
                   ui::Platform platform, const InspectorValueEditors& editors,
                   const InspectorClassLayouts& layouts, InspectorAssetContext assets,
                   StringView viewId, InspectorViewState& state,
                   InspectorPreferences& preferences) noexcept;
    ~InspectorPanel() noexcept override;

    // 보기를 만들고 세션·선택을 구독한 뒤 지금 상태를 보인다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize() noexcept;

    // 사용자 설정을 셸 설정 문맥에 붙인다(31장 세부 12 — 이 내용이 부서질 때 놓는다). settings가
    // null이면 설정의 자기 값을 쓴다. Initialize 앞에 부른다.
    void AttachSettings(config::ConfigContext* settings) noexcept {
        preferencesUse_.Attach(preferences_, settings);
    }

    // 컴포넌트 편집에 쓰는 셸 부품이다. Initialize 앞에 부른다(부르지 않으면 셸 키·Tryout이 없다).
    void SetShell(const InspectorPanelShell& shell) noexcept {
        shell_ = shell;
    }

    InspectorView* View() const noexcept {
        return view_.Get();
    }

    // 컴포넌트 트리다(시험 — Actor가 하나가 아니면 접혀 있다).
    ComponentTreeView* Components() const noexcept {
        return components_.Get();
    }

    // 컴포넌트 더하기 단추다(시험).
    ui::ActionButton* AddButton() const noexcept {
        return add_.Get();
    }

    // entry의 컴포넌트를 보이는 Actor에 더하고 고른 뒤 이름 편집을 연다(더하기 목록이 부른다).
    // 부모는 고른 첫 SceneComponent다(없으면 루트). 실패는 Warning이고 아무것도 바뀌지 않는다.
    void AddComponent(const ComponentCatalogEntry& entry) noexcept;

    // 셸 self-test 검사다(29.5절): 레벨 상태와 보기가 맞는지, self-test 프로젝트면 레벨을 만들어
    // Actor 하나를 고르고 값을 바꿔 Transaction 제목·Undo·다시 보이기를 보고
    // 캡처(Inspector.ppm)한다. 실패마다 Error 로그다.
    bool SelfCheck(const PanelSelfCheckContext& context) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnWorldReleasing(EditorWorldSource& source) noexcept override;
    void OnWorldChanged(EditorWorldSource& source) noexcept override;
    void OnWorldAdvanced(EditorWorldSource& source, bool structureChanged) noexcept override;
    void OnInspectRequested(EditorWorldSource& source,
                            Span<const ObjectHandle> objects) noexcept override;
    void OnSelectionChanged(const SelectionSet& selection,
                            const SelectionEvent& event) noexcept override;
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    // 보이는 Actor의 컴포넌트가 바뀌었을 수 있다(문서 revision·게임 진행). 트리를 다시 읽는다.
    void SyncComponents() noexcept;
    // 트리와 속성을 나누는 splitter를 만든다. 오류: 할당 실패.
    Result<void> BuildSplit() noexcept;
    // actor의 트리를 짓고 보이면 참이다. 짓지 못하면 Warning을 남기고 접는다(다음 문서 바뀜에서
    // 다시 짓는다).
    bool ShowTree(World& world, ObjectHandle actor) noexcept;
    // 잠긴 탭의 속성 대상을 components(비면 actor)로 바꾼다(편집기 선택은 그대로다).
    void ShowOwnTargets(WorldDocument& document, ObjectHandle actor,
                        Span<const ObjectHandle> components) noexcept;
    // 트리에 actor와 고른 components를 보인다(actor가 null이면 접는다).
    void ShowComponents(ObjectHandle actor, Span<const ObjectHandle> components) noexcept;
    // ComponentTreeHost다(InspectorPanelComponents.cpp).
    ComponentEditTarget EditTarget() noexcept override;
    // 이름 줄에서 고치는 글의 검사와 확정이다(47.1절). 여럿을 골랐으면 모두 그 이름이 된다.
    static bool VerifyActorName(StringView text, Text& error) noexcept;
    void RenameActors(StringView text) noexcept;
    bool CanEdit() const noexcept override;
    void DuplicateComponents(Span<const ObjectHandle> components) noexcept override;
    const EditorCommands* ShellCommands() const noexcept override;
    void FrameObject(ObjectHandle object) noexcept override;
    bool ProcessLevelKey(const ui::KeyChord& chord, bool repeat) noexcept override;

    // 방금 만든 actor의 created를 보인다. 잠긴 탭이면 자기 고름을 바꾸고, 하나면 이름 편집을,
    // 여럿이면 첫 행으로 스크롤한다.
    void ShowCreatedComponents(const ComponentEditTarget& target, ObjectHandle actor,
                               Span<const ObjectHandle> created) noexcept;

    // 이름 줄에 더하기 단추를 단다. 오류: 부품·할당 오류.
    Result<void> BuildAddButton() noexcept;
    Result<SharedPtr<ui::Element>> MakeAddMenu() noexcept;
    // 더하기 단추가 보이는지다: Actor 하나를 보이고, WorldSettings가 아니고, 바꿀 수 있다.
    bool ShowsAddButton() const noexcept;

    // 사용자가 트리에서 골랐다(비면 Actor 행).
    void OnComponentsPicked(Span<const ObjectHandle> components) noexcept;
    // 사용자 설정의 트리 높이 몫이다(0.05–0.95로 자른다).
    float ComponentTreeRatio() const noexcept;
    void SaveSplit() noexcept;
    void WatchSelection() noexcept;
    void StopWatchingSelection() noexcept;
    void Follow() noexcept;
    // selected_에 읽은 Actor와 컴포넌트를 트리와 속성에 보인다.
    void ShowRead(WorldDocument& document) noexcept;
    // selected_가 가리키는 Actor가 하나면 그것이다. 컴포넌트만 읽었으면 그 소유 Actor로 본다.
    // 여럿이면 null이다.
    ObjectHandle ReadActor(World& world) const noexcept;
    bool CheckLevelFlow(const PanelSelfCheckContext& context) noexcept;
    // 잠금 흐름이다(열린 레벨에서 보기가 Actor 하나를 보일 때 — 29장 ST6d3a).
    bool CheckLock() noexcept;
    bool CheckComponentTree(const PanelSelfCheckContext& context, ObjectHandle actor) noexcept;
    // 컴포넌트 편집 흐름이다(47.6절 CT3): 더하기 목록을 열어 캡처하고, 기본 도형 Cube를 더하면
    // 메시가 든 컴포넌트가 선택되고 이름 편집이 열리며, 되돌리면 앞 트리다.
    bool CheckComponentEdit(const PanelSelfCheckContext& context, ObjectHandle actor) noexcept;
    // Actor 속성의 컴포넌트 범주 흐름이다(47.5절 CT2): 점 광원을 Spawn해 고르면 컴포넌트 필드가
    // Actor 행과 같은 격자에 보인다.
    bool CheckComponentFields(const PanelSelfCheckContext& context) noexcept;
    // 게임 타입 검사다(30장 30.4절 9 ST7e2 — `--self-test-type`): 메모리 World에서 그 타입
    // Component를 보기에 놓아 필드 행을 보고 레벨 본문 메모리 왕복을 본다. 끝나면 보기를 레벨
    // 선택으로 되돌린다.
    bool CheckGameType(StringView toolName) noexcept;

    Allocator& allocator_;
    EditorLevelSession& session_;
    EditorWorldSource& worldSource_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    const InspectorValueEditors& editors_;
    // 클래스 배치 등록부다(모듈이 쥔다 — 29장 ST6d 세부 2).
    const InspectorClassLayouts& layouts_;
    InspectorAssetContext assets_{};
    // 보기 식별자다(탭 패널 ID — 모듈 상수).
    StringView viewId_;
    // 보기 설정·펼침 기억이다(모듈이 탭마다 쥔다 — 29장 ST6c1 세부 8).
    InspectorViewState& state_;
    // 사용자 설정이다(모듈이 쥔다 — 29장 ST6d2c2 배율 잠금).
    InspectorPreferences& preferences_;
    InspectorPreferencesUse preferencesUse_;
    // 보기보다 오래 산다(먼저 선언한다).
    PlacedPrefabGate placedPrefabs_{worldSource_};
    SharedPtr<InspectorView> view_;
    SharedPtr<ui::Element> nameArea_;
    SharedPtr<ui::Splitter> split_;
    SharedPtr<ComponentTreeView> components_;
    SharedPtr<ui::ActionButton> add_;
    InspectorPanelShell shell_{};
    // 레벨 선택을 나눠 읽는 칸이다.
    LevelSelectionView selected_;
    // 끄는 동안의 splitter 칸 값이다(끝나면 설정에 한 번 쓴다).
    float treeShare_ = 0.0f;
    float viewShare_ = 0.0f;
    bool resizing_ = false;
    EditDocument* document_ = nullptr;
    // 보던 World를 놓는 중이다(OnWorldReleasing부터 OnWorldChanged까지 — 선택을 따르지 않는다).
    bool releasing_ = false;
    uint64 requestId_ = 0;
    bool listening_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
