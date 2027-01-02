#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorClassLayout.h>
#include <EditorBackend/InspectorDefaultsProvider.h>
#include <Inspector/InspectorEditGate.h>
#include <Inspector/InspectorTargets.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorViewState.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class PropertyGrid;
class TextLabel;
class TextShaper;
class UiTimer;
struct PropertyGridCustomFilter;

} // namespace rocks::ui

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class EditorNotifications;
class InspectorNameArea;
class InspectorSource;

// 기본 보기 식별자다(격자 펼침·열 폭 저장 키 앞말 — UE DetailsView 식별자).
inline constexpr StringView InspectorDefaultViewId = "Inspector";

// EditorFramework/Shell/AssetDetailsLayout.h다(보기 하나의 배치 — 29장 ST6d4).
struct InspectorInstanceLayout;

// InspectorView::Initialize 인자다. editors는 보기보다 오래 산다(모듈 등록부). viewId는 보기보다
// 오래 사는 글자다(상수). state는 보기 설정·펼침 기억이다(29장 ST6c1 세부 8 — null이면 기억 없이
// 격자 기본, 있으면 보기보다 오래 산다). layouts는 클래스 배치 등록부다(29장 ST6d 세부 2 — null이면
// 배치 없음, 있으면 보기보다 오래 산다). preferences는 사용자 설정이다(29장 ST6d2c2 — null이면 배율
// 잠금 버튼이 없고 비율 맞춤도 없다, 있으면 보기보다 오래 산다). lockable이면 격자 위에 이름
// 줄(선택 이름·잠금 단추 — 29장 ST6d3a, UE bLockable)을 둔다. customNameArea면 이름 줄을 만들되
// 배치하지 않는다 — 호출자가 NameArea()를 자기 자식으로 놓는다(47장 STD293, UE
// bCustomNameAreaLocation. lockable이 아니면 Initialize가 InvalidArgument다). defaults는
// 다름·되돌리기 hook이다 (31장 STD132 — null이면 클래스 기본값·노드 기준, 있으면 보기보다 오래
// 산다). editGate는 행 편집 상태 hook이다(31장 세부 14 c1 — null이면 필드 메타·편집 명령만, 있으면
// 보기보다 오래 산다). notifications는 버튼 함수의 실패를 보일 셸 알림이다(Docs/Design/
// ScriptRuntime/55-EI13.ko.md b3-D7 — null이면 Warning 로그만, 있으면 보기보다 오래 산다).
// valueColumnRatio는 값 열의 처음 비율이다(UE FDetailsViewArgs::ColumnWidth —
// World Settings 패널은 0.5, 41.3절 2). 0 초과 1 미만이 아니거나 NaN이면 Initialize가
// InvalidArgument다. emptyText는 대상이 없을 때의 안내 글이다(비면 "Select an object to view
// details.").
struct InspectorViewArgs {
    const InspectorValueEditors* editors = nullptr;
    StringView viewId = InspectorDefaultViewId;
    InspectorViewState* state = nullptr;
    const InspectorClassLayouts* layouts = nullptr;
    InspectorPreferences* preferences = nullptr;
    bool lockable = false;
    bool customNameArea = false;
    InspectorDefaultsProvider* defaults = nullptr;
    InspectorEditGate* editGate = nullptr;
    EditorNotifications* notifications = nullptr;
    float valueColumnRatio = ui::PropertyGridValueColumnRatio;
    // 오른쪽(되돌리기) 열의 최소 폭이다.
    float rightColumnWidth = ui::PropertyGridRightColumnMinWidth;
    // 이 보기에만 거는 배치다(29장 ST6d4 — 같은 타입의 등록부 배치 대신). 보기가 빌리므로 배열과
    // customize가 잡은 상태는 보기를 놓을 때까지 산다. 같은 타입이 둘이면 Initialize가
    // InvalidArgument, InspectorMaxInstanceLayouts를 넘으면 CapacityExceeded다.
    Span<const InspectorInstanceLayout> instanceLayouts{};
    Optional<TextLiteral> emptyText{};
    // 보기 메뉴에 더하는 거르기다(비면 없음 — UE SetCustomFilterDelegate).
    SharedPtr<ui::PropertyGridCustomFilter> customFilter{};
};

// Inspector 보기다(Docs/Design/RocksStrata 29장 STD108·STD113 — UE SDetailsView).
// 대상(InspectorTargets) 의 반사 필드를 속성 격자(PropertyGrid)로 보이고, 값 바꿈은 값 칸 →
// FieldHandle → 편집 명령으로 간다. 대상이 없으면 가운데에 안내 글을 보인다("Select an object to
// view details." — UE SDetailNameArea와 같은 글, 또는 ShowMessage 글).
//
// 다시 읽기(STD113): 대상 문서의 revision 통지마다 다음 프레임에 한 번(같은 프레임 통지는 합친다,
// 화면 트리 밖이면 바로) 값을 다시 읽어 행 상태를 고치고(PropertyGrid::UpdateItemStates) 값 칸을
// 다시 보인다 — 초점을 가진 칸은 그대로 둔다(편집 중인 글자를 덮지 않는다). 자기 끌기 중의
// revision은 무시하고(끌기 행은 원본이 바로 다시 읽는다) 끝난 뒤의 revision에서 맞춘다. 호스트의
// UI 언어가 바뀌어도 다음 프레임에 다시 읽는다(언어 이름처럼 UI 언어로 짓는 값 칸 글자 —
// Localization 8.4절 LZ5e5b4, UE SCulturePickerCombo의 글자 속성). 대상이
// 지워졌으면 빼고 다시 짓는다. 선택을 따르는 것은 호출자 몫이다(레벨 패널 — STD107). 소유
// 스레드(편집기 UI 스레드) 전용이고 대상 문서보다 오래 살면 문서가 사라지기 전에 ForgetDocument나
// SetTargets로 놓는다.
//
// 사용 예:
//   auto view = SharedPtr<InspectorView>::TryMake(allocator, allocator, shaper, platform);
//   (void)view.Value()->Initialize({.editors = &editors});
//   const ObjectHandle selected[] = {actor};
//   (void)view.Value()->SetTargets({.document = &document, .commands = &commands,
//                                   .objects = selected});
class ROCKS_INSPECTOR_API InspectorView final : public ui::Element, private DocumentListener {
    ROCKS_UI_ELEMENT(InspectorView, ui::Element)

public:
    InspectorView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                  ui::Platform platform) noexcept;
    ~InspectorView() noexcept override;

    // 격자·안내 글을 만든다(처음은 대상 없음 안내). 한 번만 부른다(AlreadyExists). 오류: 셰이퍼나
    // 등록부가 없으면 InvalidArgument, 격자 만들기 오류, 할당 실패.
    Result<void> Initialize(const InspectorViewArgs& args) noexcept;

    // 대상을 바꾸고 격자를 다시 묶는다(문서 구독도 바꾼다). 남은 대상이 없으면 대상 없음 안내다.
    // 오류는 InspectorSource::SetTargets와 같다(보기는 대상 없음 안내가 된다).
    Result<void> SetTargets(const InspectorTargets& targets) noexcept;

    // 대상을 비우고 message를 안내 글로 보인다(예: 레벨이 없음). 오류: 초기화 전 NotReady, 글자
    // 묶기 오류.
    Result<void> ShowMessage(const Text& message) noexcept;

    // 대상 문서가 이미 사라졌을 때(레벨 닫힘 — 세션이 닫은 뒤 알린다) 구독을 풀지 않고 잊고 대상을
    // 비운다. 그 뒤 SetTargets나 ShowMessage로 새 상태를 보인다.
    void ForgetDocument() noexcept;

    // 잠금이다(29장 ST6d3a — UE 디테일 자물쇠). 잠금은 SetTargets를 막지 않는다 — 선택 따르기는
    // 호출자 몫이고 잠긴 보기는 호출자가 선택을 넘기지 않는다(Inspector 패널). 대상이 0이 되면
    // (지워진 대상 빼기·ShowMessage·ForgetDocument·빈 SetTargets) 저절로 풀린다(UE "viewing
    // nothing"). SetLocked 오류: 초기화 전 NotReady, lockable이 아닌 보기를 잠그면 Unsupported,
    // 대상 없이 잠그면 WrongContext. 바뀌면(단추·저절로 풀림 포함) SetOnLockChanged 콜백을 부른다 —
    // 보기 동작의 끝에 부르므로 콜백에서 SetTargets를 불러도 된다(패널은 풀리면 선택을 따른다).
    bool IsLocked() const noexcept {
        return locked_;
    }

    Result<void> SetLocked(bool locked) noexcept;
    void SetOnLockChanged(Delegate<void(bool)>&& callback) noexcept;

    // 에셋 참조 행이 쓰는 에셋 문맥을 준다(29장 ST6b3d 세부 5 — Initialize 앞뒤 어느 때나, 다음
    // 후보·고르기부터 쓴다). 문맥의 세션·브라우저 연결은 보기보다 오래 산다.
    void SetAssetContext(InspectorAssetContext context) noexcept;

    // 도는 게임의 값을 따라가게 다음 프레임에 다시 읽는다(Docs/Design/RocksStrata 54.4절 — 게임
    // 프레임마다 부른다). 읽는 데 오래 걸리는 대상이면 그 시간에 맞춰 건너뛰어 화면이 느려지지
    // 않는다. 숨은 탭은 다시 보일 때 읽는다.
    void FollowLiveValues() noexcept;

    // 밀린 다시 읽기를 지금 한다(시험·self-test가 프레임 없이 확인할 때).
    void FlushPending() noexcept;

    // 이 보기의 행을 끄는 중인지다. 같은 문서를 보는 다른 보기의 끌기는 세지 않는다(그것까지는
    // EditDocument::OpenDrags).
    bool IsDragging() const noexcept;

    usize TargetCount() const noexcept;
    // 격자를 보이는 중인지다(거짓이면 안내 글).
    bool IsShowingGrid() const noexcept;
    // persistId 행의 값 연결이다(없으면 IsValid 거짓 — self-test·시험).
    FieldHandle FindField(StringView persistId) noexcept;
    // 다시 보일 수 있는 값 칸 수다(시험).
    usize LiveCellCount() const noexcept;

    ui::PropertyGrid* Grid() const noexcept;
    ui::TextLabel* Message() const noexcept;
    // 이름 줄이다(lockable이 아니면 null — 시험).
    InspectorNameArea* NameArea() const noexcept;
    // 대상이 속한 Actor들을 겹치지 않게 out에 더한다(이름 줄이 이름을 바꾸는 것 — World 객체가
    // 아니면 더하지 않는다). 오류: Initialize 전 NotReady, 할당 실패.
    Result<void> NamedActors(Array<ObjectHandle>& out) const noexcept;
    // customNameArea 보기의 이름 줄을 호출자가 자식으로 놓을 때 쓴다(없으면 null).
    SharedPtr<ui::Element> SharedNameArea() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    // 호스트 UI 언어가 지난번과 다르면 다시 읽기를 건다(처음 측정은 기억만 한다).
    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;
    // 다음 프레임 다시 읽기를 건다(화면 트리 밖이면 canRunNow일 때 바로 — revision 통지·다시 짓기
    // 요청, 거짓이면 미뤄 두기만 한다).
    void ScheduleReread(bool canRunNow) noexcept;

    void Watch(EditDocument* document) noexcept;
    Result<void> StartFrameWork() noexcept;
    void RunFrameWork() noexcept;
    void Reread() noexcept;
    // 격자를 다시 묶고 대상 유무에 따라 격자·대상 없음 안내를 보인다.
    void ShowTargets() noexcept;
    Result<void> ShowLabel(const Text& message) noexcept;
    void ShowGrid(bool shown) noexcept;
    const ui::Element* FocusedElement() const noexcept;
    // 잠금을 바꾸고 아이콘·알림을 맞춘다(같으면 아무것도 안 한다).
    void ApplyLock(bool locked) noexcept;
    // actors의 label이 모두 같으면 그 이름, 아니면 빈 Text다.
    Text CommonActorName(World& world, Span<const ObjectHandle> actors) const noexcept;
    // 이름 줄 선택 이름을 고친다(29장 ST6d3a — 실패는 Warning).
    void UpdateName() noexcept;
    // 이름 줄을 이 보기가 놓는지다(보이는 때만).
    bool PlacesNameArea() const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    UniquePtr<InspectorSource> source_;
    SharedPtr<ui::PropertyGrid> grid_;
    SharedPtr<ui::TextLabel> message_;
    SharedPtr<InspectorNameArea> nameArea_;
    bool customNameArea_ = false;
    Delegate<void(bool)> lockChanged_;
    SharedPtr<ui::UiTimer> frameTimer_;
    EditDocument* watched_ = nullptr;
    InspectorAssetContext assets_{};
    // 마지막으로 본 호스트 UI 언어다(빈 값 = 아직 측정 전).
    String textCulture_;
    // 대상이 없을 때의 안내 글이다(Initialize가 정한다).
    Optional<TextLiteral> emptyText_;
    bool rereadPending_ = false;
    // 이 시각(platform::MonotonicTicks)이 지나야 FollowLiveValues가 다시 읽는다.
    uint64 nextLiveReread_ = 0;
    bool initialized_ = false;
    bool locked_ = false;
};

} // namespace rocks::editor
