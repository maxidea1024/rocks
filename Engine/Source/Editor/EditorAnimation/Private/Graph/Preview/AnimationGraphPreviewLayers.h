#pragma once

#include "AnimationGraphHeldLayer.h"
#include "AnimationGraphLayerIssue.h"
#include "AnimationGraphLayerPlace.h"
#include "AnimationGraphPlayedCall.h"
#include "AnimationGraphPreviewValues.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;
class SkeletalMeshComponent;
struct AnimationLayerState;

} // namespace rocks

namespace rocks::editor {

// 미리 보기에서 Layer 노드에 고른 그래프의 주인이다(Docs/Design/AnimationGraph 27.4절). 고른 것은
// 창을 닫을 때까지 남고 에셋에 적지 않는다. 도는 판에 있는 노드의 것만 컴포넌트에 주고, 받지 않은
// 까닭을 기억한다. 어느 노드가 도는지는 AnimationGraphPreviewValues가 안다.
//
// 사용 예:
//   (void)layers.Choose({.outer = scope, .node = layer}, rifleGraph);   // 사용자가 골랐다
//   layers.OpenChosen(packages);                                        // 문서를 읽기 전
//   // 프레임마다, 캐릭터를 진행하기 전
//   layers.Look(mesh, target);
//   (void)layers.Give(mesh, target, mesh.LoadedAnimationGraph()->programHash);
//   if (const auto* issue = layers.FindIssue(place)) { ... }
//
// 스레드: UI 스레드 전용이다.
class AnimationGraphPreviewLayers final {
public:
    using Target = AnimationGraphPreviewValues::Target;

    // values는 이 객체보다 오래 산다.
    AnimationGraphPreviewLayers(Allocator& allocator, AnimationGraphPreviewValues& values) noexcept;

    AnimationGraphPreviewLayers(const AnimationGraphPreviewLayers&) = delete;
    AnimationGraphPreviewLayers& operator=(const AnimationGraphPreviewLayers&) = delete;

    // --- 고르기 ---

    // 고른 그래프다. 없으면 null이다. 노드의 기본 그래프가 돈다.
    AssetId Chosen(const AnimationGraphLayerPlace& place) const noexcept;
    // 그래프를 고른다. null이면 기본으로 되돌린다. 같은 것을 다시 골라도 앞의 까닭을 지우고 다시
    // 준다. 오류: 할당 실패. 실패하면 그대로다.
    Result<void> Choose(const AnimationGraphLayerPlace& place, AssetId graph) noexcept;
    // Choose할 때마다 커진다. 처음은 0이다.
    uint64 Revision() const noexcept {
        return revision_;
    }

    // --- 끼운 그래프(27.5절) ---

    // place의 노드에 graph를 끼운다. 거기에 고른 것보다 먼저이고, 도는 판에서 그 노드의 경로가
    // path일 때만 준다. 고른 것이 아니므로 Chosen과 VisitNews에는 없고 까닭은 FindIssue가 답한다.
    // program은 그 그래프의 지금 판이다. 컴포넌트가 받지 않은 것은 판이 바뀌면 다시 준다. 같은
    // 것이면 할 일이 없다.
    void Insert(const AnimationGraphLayerPlace& place, Name path, AssetId graph,
                const Optional<ContentHash>& program) noexcept;
    // 끼운 것을 거둔다. 고른 그래프나 기본 그래프가 돌아온다. 없으면 할 일이 없다.
    void ClearInserted() noexcept;
    bool HasInserted() const noexcept {
        return inserted_.HasValue();
    }

    // 고른 그래프와 그것이 부르는 그래프의 패키지를 연다. 이미 열린 것은 그대로다. 열지 못하면
    // Warning 로그를 그래프마다 한 번 남긴다.
    void OpenChosen(EditorPackageSet& packages) noexcept;

    // --- 컴포넌트 ---

    // 컴포넌트가 고른 레이어를 모두 버렸다. 다음 Give가 처음부터 준다.
    void Forget() noexcept;
    // 준 것을 컴포넌트에서 모두 되돌리고 잊는다. 이 그래프의 자리(target의 앞붙임)를 옮기기 전에
    // 부른다. 되돌리지 못해도 잊는다. 오류: SetAnimationLayers의 오류, 할당 실패.
    Result<void> Withdraw(SkeletalMeshComponent& mesh, const Target& target) noexcept;
    // 앞서 준 것이 어떻게 됐는지 읽는다.
    void Look(const SkeletalMeshComponent& mesh, const Target& target) noexcept;
    // 도는 판의 Layer 노드에 고른 그래프를 준다. main은 도는 그래프의 programHash다. 바뀐 것이
    // 없으면 할 일이 없다. 실패하면 앞의 것을 두고, 줄 것이나 도는 판이 바뀔 때까지 되풀이하지
    // 않는다. 오류: SetAnimationLayers의 오류, 할당 실패.
    Result<void> Give(SkeletalMeshComponent& mesh, const Target& target,
                      const ContentHash& main) noexcept;
    // 준 것 가운데 로드나 다음 갱신을 기다리는 것이 있는지다. 마지막 Look이 본 것이다.
    bool IsWaiting() const noexcept;

    // --- 받지 않은 까닭 ---

    // 지금 고른 것이 돌지 않는 까닭이다. 없으면 null이다. 다음 변경까지 유효하다.
    const AnimationGraphLayerIssue* FindIssue(const AnimationGraphLayerPlace& place) const noexcept;
    // FindIssue의 결과가 바뀔 때마다 커진다. 처음은 0이다.
    uint64 IssueRevision() const noexcept {
        return issueRevision_;
    }

    bool HasNews() const noexcept;
    // 아직 알리지 않은 까닭을 visitor에 한 번씩 준다. 같은 까닭은 다시 고를 때까지 되풀이하지
    // 않는다.
    void VisitNews(const Delegate<void(const AnimationGraphLayerIssue&)>& visitor) noexcept;

private:
    struct Choice {
        AnimationGraphLayerPlace place;
        AssetId graph{};
        // 같은 오류를 읽을 때마다 남기지 않으려고 마지막 것을 둔다.
        ErrorCode openError = ErrorCode::None;
    };

    // 컴포넌트에 준 것이다.
    struct Given {
        AnimationGraphLayerPlace place;
        // 문서의 pool 것이다.
        Name path;
        AssetId graph{};
        // 고른 그래프의 묶음이다.
        uint32 scope = 0;
        // 준 때의 도는 판과 고른 그래프의 판이다.
        ContentHash main{};
        Optional<ContentHash> own;
        // 컴포넌트가 버렸다. 판이 바뀌면 다시 준다.
        bool isDropped = false;
        bool isWaiting = true;
        // 고른 것이 아니라 끼운 것이다. scope는 뜻이 없다.
        bool isInserted = false;
    };

    struct Inserted {
        AnimationGraphLayerPlace place;
        Name path;
        AssetId graph{};
        Optional<ContentHash> program;
    };

    struct Issue {
        AnimationGraphLayerIssue what;
        // 지금도 그런지다. 고쳐진 뒤에도 기억해 같은 것을 다시 알리지 않는다.
        bool isLive = true;
        bool isNew = true;
    };

    // 준 그래프의 지금 판이다.
    Optional<ContentHash> ProgramOf(const Given& given) const noexcept;
    // 지금도 그 자리에 넣으려는 것인지다.
    bool IsWanted(const Given& given) const noexcept;
    bool IsStale(const Given& given, const ContentHash& main) const noexcept;
    // calls의 고른 것을 모은다.
    Result<void> Plan(Span<const AnimationGraphPlayedCall> calls, const ContentHash& main,
                      Array<Given>& out) const noexcept;
    // given_과 next의 차이를 한 번에 준다. next의 상태를 채운다.
    Result<void> Send(SkeletalMeshComponent& mesh, const Target& target, const ContentHash& main,
                      Array<Given>& next) noexcept;
    bool IsFailedPlan(Span<const Given> next, const ContentHash& main) const noexcept;
    const Given* FindGiven(Name path) const noexcept;
    void Hold(const Given& given) noexcept;
    void Unhold(const AnimationGraphLayerPlace& place) noexcept;
    void NoteIssue(const Given& given, const AnimationLayerState& state,
                   const Target& target) noexcept;
    void SettleIssue(const AnimationGraphLayerPlace& place) noexcept;

    Allocator& allocator_;
    AnimationGraphPreviewValues& values_;
    Array<Choice> choices_;
    Optional<Inserted> inserted_;
    Array<Given> given_;
    Array<AnimationGraphHeldLayer> held_;
    Array<Issue> issues_;
    // 주지 못한 목록과 그때의 도는 판이다.
    Array<Given> failed_;
    Optional<ContentHash> failedMain_;
    // 마지막 Give가 본 AnimationGraphPreviewValues::PlaceRevision이다.
    Optional<uint64> seenPlaces_;
    uint64 revision_ = 0;
    uint64 issueRevision_ = 0;
};

} // namespace rocks::editor
