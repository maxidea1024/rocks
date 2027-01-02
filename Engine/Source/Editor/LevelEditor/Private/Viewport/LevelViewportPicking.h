#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/Modes/EditorPickedItem.h>
#include <Object/ObjectHandle.h>
#include <RenderData/EditorPicking.h>
#include <RenderData/RenderIds.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 렌더 인스턴스 id와 묶음의 자리 → 컴포넌트와 그 인스턴스 번호 함수 꼴이다(Docs/Design/
// RocksStrata 42.9절 4). 비면 그 id나 자리는 지난 generation이거나 모르는 인스턴스다(빈 곳). 시험이
// 가짜를 건다.
using LevelViewportComponentResolver =
    Delegate<Optional<EditorPickedItem>(render::RenderInstanceId, render::EditorPickInstanceSlot)>;

// 편집 요소(모양 선·화살표·billboard) id → 컴포넌트 handle 함수 꼴이다(42.9절 4 — 결과의 packet
// 프레임 번호와 요소 id, Renderer 49.8절). 비면 그 요소는 빈 곳이다. 시험이 가짜를 건다.
using LevelViewportElementResolver = Delegate<Optional<ObjectHandle>(uint64, uint32)>;

// 지형 id → 지형 component다(비면 RenderSceneSubsystem::FindTerrainComponent — 시험이 가짜를 건다).
using LevelViewportTerrainResolver = Delegate<Optional<ObjectHandle>(render::RenderTerrainId)>;

// 클릭에 맞은 것을 편집 모드에 먼저 묻는 함수 꼴이다(51.5절 — EditorMode::OnPicked). 빈 곳이면
// 비었다. 참이면 모드가 받았고 선택은 바뀌지 않는다.
using LevelViewportPickedHandler =
    Delegate<bool(const EditorViewportClick&, const EditorPickedItem&)>;

// 오른쪽 클릭의 선택이 끝나 메뉴를 열 때 부르는 함수 꼴이다(42.13절). 결과에서 누른 자리의 깊이를
// 읽는다.
using LevelViewportMenuHandler =
    Delegate<void(const EditorViewportClick&, const render::EditorPickResult&)>;

// picking 대기열 원소의 상태다(42.9절 3).
enum class LevelViewportPickState : uint8 {
    // 아직 장면 프레임에 실리지 않았다.
    Waiting,
    // CollectEditorPicks가 넘겼다(프레임이 받아들여지기를 기다린다).
    Loaded,
    // 실은 프레임이 받아들여졌다(결과를 기다린다).
    Sent
};

// picking 대기열 원소다(클릭 하나 또는 사각형 하나).
struct LevelViewportPickEntry {
    uint64 request = 0;
    render::EditorPickKind kind = render::EditorPickKind::Point;
    // Point: 출력 픽셀이다.
    IntVec2 point{};
    // Rect: 출력 픽셀 사각형이다(끝 포함, 누른 자리 → 뗀 자리).
    IntVec2 rectMin{};
    IntVec2 rectMax{};
    // 클릭이다(Point). 모드에 그대로 넘긴다.
    EditorViewportClick click{};
    // 결과를 모드에 먼저 물을지다(Point). 누른 뒤로 모드가 바뀌면 거짓이다.
    bool asksMode = false;
    // 뗄 때 수정키다(클릭·사각형).
    EditorViewportModifiers modifiers{};
    // 사각형이 직교 viewport의 것인가다(Ctrl 빼기 규칙 — 42.9절 4).
    bool orthographic = false;
    LevelViewportPickState state = LevelViewportPickState::Waiting;
};

// 맞은 것이다(47장 47.4절 — 맞은 컴포넌트와 그 소유 Actor). 빈 곳은 셋 다 null이다.
struct LevelViewportPickHit {
    ObjectHandle actor{};
    ObjectHandle component{};
    // Actor::PickTarget으로 바꾸기 전의 컴포넌트다. 고를 것이 없어도 null이 아닐 수 있다.
    ObjectHandle picked{};
    // picked의 인스턴스 번호다(EditorPickedItem::instance).
    int32 instance = -1;

    bool IsEmpty() const noexcept {
        return actor.IsNull();
    }
};

// 레벨 viewport 패널의 picking 몫이다(Docs/Design/RocksStrata 42.9절 3·4 — UE
// LevelViewportClickSelection·FrustumSelect/BoxSelect의 hit proxy 판정과 ClickElement·
// ClickBackdrop 선택 규칙). 클릭·사각형을 요청 대기열에 넣고, 장면 프레임에 싣고(Collect —
// CollectEditorPicks), 결과가 오면 id → actor로 올려 문서 선택을 바꾼다(EditCommands::Select 기록
// 하나 — 제목 UE "Clicking on Elements"·"Clicking Background"·"Marquee Select"). 컴포넌트를 고르는
// 조건은 47장 47.1절이다(그 Actor만 골라진 채 두 번 누르기, 컴포넌트가 골라졌으면 한 번 누르기).
//
// - 요청 번호는 1부터 늘고 Bind로 레벨이 바뀌어도 다시 쓰지 않는다(늦게 온 옛 결과가 새 요청과
//   짝지어지지 않게).
// - 실렸는데 다음 Collect까지 NoteDrawn이 없으면(프레임 거부·건너뜀) 다시 싣는다.
// - 결과는 도착 순으로 적용한다. 이미 적용한 번호보다 앞 번호 결과와 모르는 번호 결과는 버린다
//   (Debug). 결과를 적용하면 그보다 앞 번호의 보낸 원소는 대기열에서 뺀다(잃은 결과가 뒤 클릭을
//   막지 않는다). Rejected 결과는 그 원소를 아무 일 없이 닫는다. 잃은 결과(DropSent)는 보낸 원소를
//   모두 버린다(어느 것인지 모른다 — 뒤에 온 결과는 모르는 번호로 버려진다).
//
// 사용 예(패널):
//   picking_.Bind(session_.GetWorld(), session_.Document(), &session_.Commands());
//   (void)picking_.RequestClick(click, viewport_->PixelSize());   // OnClick
//   (void)picking_.Collect(out);                                 // CollectEditorPicks
//   picking_.NoteDrawn();                                        // OnSceneViewDrawn
//   picking_.ApplyResult(result);                                // OnEditorPickResult
//
// 셸 UI 스레드 전용이다. Bind한 World·문서·명령은 다음 Bind(또는 Unbind)까지 산다.
class LevelViewportPicking {
public:
    explicit LevelViewportPicking(Allocator& allocator) noexcept;

    LevelViewportPicking(const LevelViewportPicking&) = delete;
    LevelViewportPicking& operator=(const LevelViewportPicking&) = delete;

    // 판정 대상(편집 World·그 문서·명령)을 건다. 대기열을 비운다(레벨이 바뀌었다 — 42.9절 3).
    // 셋 가운데 하나라도 null이면 대상이 없다(요청을 받지 않는다).
    void Bind(World* world, EditDocument* document, EditCommands* commands) noexcept;

    // id → 컴포넌트 함수를 건다(비우면 World의 RenderSceneSubsystem::FindComponent — 시험이 가짜를
    // 건다).
    void SetResolver(LevelViewportComponentResolver&& resolver) noexcept;

    // 편집 요소 → 컴포넌트 함수를 건다(비우면 World의
    // RenderSceneSubsystem::FindVisualizerComponent — 시험이 가짜를 건다).
    void SetElementResolver(LevelViewportElementResolver&& resolver) noexcept;

    // 지형 id → component 함수를 건다(비우면 World의
    // RenderSceneSubsystem::FindTerrainComponent — 시험이 가짜를 건다).
    void SetTerrainResolver(LevelViewportTerrainResolver&& resolver) noexcept;

    // 클릭 결과를 먼저 물을 곳을 건다(비우면 묻지 않는다).
    void SetOnPicked(LevelViewportPickedHandler&& handler) noexcept;

    // 오른쪽 클릭 뒤 메뉴를 열 곳을 건다(비우면 열지 않는다). Ctrl을 누른 클릭과 모드가 받은 클릭은
    // 오지 않는다(UE OpenContextMenu).
    void SetOnMenu(LevelViewportMenuHandler&& handler) noexcept;

    // 편집 모드가 바뀌었다. 기다리는 클릭은 모드에 묻지 않고 보통 선택을 한다(누를 때의 모드가 받을
    // 것이었으므로).
    void ForgetMode() noexcept;

    // 클릭을 대기열에 넣는다. viewSize는 viewport 물리 크기(출력 크기)다. 오류: 대상이 없거나
    // viewSize가 비었으면 InvalidArgument, 할당 실패.
    Result<void> RequestClick(const EditorViewportClick& click, IntVec2 viewSize) noexcept;

    // 사각형을 대기열에 넣는다(끝점은 이미 출력 픽셀 — EditorViewportMarquee). 오류: 대상이
    // 없으면 InvalidArgument, 할당 실패.
    Result<void> RequestMarquee(const EditorViewportMarquee& marquee) noexcept;

    // 대기·실림 원소의 요청을 out 끝에 더하고 실림으로 적는다(view 칸은 등록부가 채운다).
    // 오류: 할당 실패(더한 것은 out에서 뺀다).
    Result<void> Collect(Array<render::EditorPickRequest>& out) noexcept;

    // 실림 원소를 대기로 돌린다 — Collect가 더한 요청이 그 프레임에서 빠졌다(같은 view의 다른
    // 요청을 싣지 못했다). 부르지 않으면 NoteDrawn이 보내지 않은 원소를 보냄으로 적는다.
    void ReleaseLoaded() noexcept;

    // 실은 프레임이 받아들여졌다 — 실림 원소를 보냄으로 적는다.
    void NoteDrawn() noexcept;

    // 결과 하나를 적용한다(위 도착 순 규칙).
    void ApplyResult(const render::EditorPickResult& result) noexcept;

    // 결과 하나를 잃었다 — 보낸 원소를 모두 버린다(기다림이 끝난다).
    void DropSent() noexcept;

    // 결과를 기다리는 원소(실림·보냄)나 아직 싣지 않은 원소가 있는가다(패널이 다시 그리기를
    // 청한다 — Realtime이 꺼져도 결과를 거둘 다음 프레임이 돈다).
    bool HasPending() const noexcept {
        return !entries_.IsEmpty();
    }

    // 대기열이다(시험).
    Span<const LevelViewportPickEntry> Entries() const noexcept {
        return entries_.View();
    }

    // 적용한 결과 수(Rejected 포함 — 시험·self-test gate)다.
    uint64 AppliedResults() const noexcept {
        return appliedResults_;
    }

private:
    bool IsBound() const noexcept {
        return world_ != nullptr && document_ != nullptr && commands_ != nullptr;
    }

    Result<void> Push(const LevelViewportPickEntry& entry) noexcept;
    // 결과의 인스턴스 칸이 맞은 것이다(지난 generation·모르는 id·지워진 묶음 자리면 빈 곳).
    LevelViewportPickHit HitOfInstance(const render::EditorPickResult& result,
                                       usize cell) const noexcept;
    // frame 결과의 편집 요소 id가 맞은 것이다(모르는 id면 빈 곳).
    LevelViewportPickHit HitOfElement(uint64 frame, uint32 element) const noexcept;
    // 지형 id가 맞은 것이다(지난 generation·모르는 id면 빈 곳).
    LevelViewportPickHit HitOfTerrain(render::RenderTerrainId terrain) const noexcept;
    // 컴포넌트와 그 소유 actor다(비었거나 파괴 대기·이 World 밖이면 빈 곳).
    LevelViewportPickHit HitOfComponent(const Optional<ObjectHandle>& component) const noexcept;
    // 점 결과 칸 하나가 맞은 것이다(인스턴스·지형·편집 요소 칸).
    LevelViewportPickHit HitAt(const render::EditorPickResult& result, usize cell) const noexcept;
    // 점 결과의 칸을 차례로 visit에 준다(42.9절 1 — 자른 영역 가운데 칸 먼저, 그다음 행 순서).
    // visit이 참을 돌려주면 멈춘다. 크기가 맞지 않는 결과면 부르지 않는다.
    template <class Visit>
    static void VisitPointCells(const render::EditorPickResult& result, Visit&& visit) noexcept;
    // 점 결과에서 고를 Actor가 있는 첫 칸이 맞은 것이다.
    LevelViewportPickHit PickPoint(const render::EditorPickResult& result) const noexcept;
    // 점 결과에서 모드에 줄 것이다: 맞은 컴포넌트가 있는 첫 칸이다. 그보다 먼저 인스턴스 묶음의
    // 사라진 자리를 만나면 옆의 것을 대신 주지 않고 비운다.
    EditorPickedItem PickItem(const render::EditorPickResult& result) const noexcept;
    // 사각형 결과의 actor 집합이다(중복 없음, Spawn 순서). 오류: 할당 실패.
    Result<void> PickRect(const render::EditorPickResult& result,
                          Array<ObjectHandle>& out) const noexcept;
    void ApplyClick(const LevelViewportPickEntry& entry, const LevelViewportPickHit& hit) noexcept;
    // 사각형으로 뺀다(actors와 그 고른 컴포넌트).
    void RemoveMarquee(Span<const ObjectHandle> actors) noexcept;
    void ApplyMarquee(const LevelViewportPickEntry& entry,
                      Span<const ObjectHandle> actors) noexcept;
    // 선택 명령을 보낸다(실패는 Warning).
    void Select(SelectionMode mode, Span<const ObjectHandle> handles, StringView title) noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    EditDocument* document_ = nullptr;
    EditCommands* commands_ = nullptr;
    LevelViewportComponentResolver resolver_;
    LevelViewportElementResolver elementResolver_;
    LevelViewportTerrainResolver terrainResolver_;
    LevelViewportMenuHandler onMenu_;
    LevelViewportPickedHandler onPicked_;
    Array<LevelViewportPickEntry> entries_;
    // 지금 선택을 나눠 읽는 칸이다(클릭·사각형마다 다시 읽는다).
    LevelSelectionView selected_;
    uint64 nextRequest_ = 1;
    // 마지막으로 적용한 요청 번호다(0이면 없음).
    uint64 lastApplied_ = 0;
    uint64 appliedResults_ = 0;
};

} // namespace rocks::editor
