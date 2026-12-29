#pragma once

#include "AnimationGraphLiveTarget.h"
#include "AnimationGraphTracedPlace.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

namespace rocks {

class Engine;
class SkeletalMeshComponent;
class World;

} // namespace rocks

namespace rocks::editor {

class AnimationGraphEditorRegistration;
class AnimationGraphWindow;
class ShellExtensions;
struct ShellTryoutSession;

// 그래프 창의 그래프를 재생하는 다른 캐릭터를 찾고, 찾은 것에 다시
// 닿는다(Docs/Design/AnimationGraph 26.6절): 편집기에서 도는 게임의 캐릭터와, 이 그래프를 부르는
// 그래프의 창이 보이는 캐릭터. UI 스레드 전용이다.
//
// 사용 예:
//   AnimationGraphTargetFinder finder(allocator, {.extensions = ..., .windows = ..., .window =
//   ...}); Array<AnimationGraphLiveTarget> targets(allocator); if (auto listed =
//   finder.List(targets); !listed) { ... }   // 메뉴를 열 때 finder.Visit(targets[0], visitor); //
//   프레임마다
class AnimationGraphTargetFinder final {
public:
    using Visitor = Delegate<void(SkeletalMeshComponent&, SkeletalMeshGraphRole)>;

    // 모두 이 객체보다 오래 산다.
    struct Args {
        // 셸의 Tryout을 얻는다. 없으면 게임의 캐릭터는 없다.
        const ShellExtensions* extensions = nullptr;
        // 열린 그래프 창들이다. 없으면 다른 창의 캐릭터는 없다.
        const AnimationGraphEditorRegistration* windows = nullptr;
        // 대상을 찾는 창이다.
        const AnimationGraphWindow* window = nullptr;
    };

    // 대상에 닿은 결과다.
    enum class Reach : uint8 {
        Reached,
        // 셸이 게임을 진행하는 중처럼 지금은 볼 수 없다. 대상은 있을 수 있다.
        Busy,
        // 게임이나 창이 끝났거나 캐릭터가 사라졌다.
        Gone
    };

    AnimationGraphTargetFinder(Allocator& allocator, const Args& args) noexcept
        : allocator_(allocator), args_(args), trace_(allocator), actors_(allocator),
          components_(allocator), graphs_(allocator), place_(allocator) {
    }

    AnimationGraphTargetFinder(const AnimationGraphTargetFinder&) = delete;
    AnimationGraphTargetFinder& operator=(const AnimationGraphTargetFinder&) = delete;

    // 지금 있는 대상을 out의 뒤에 더한다. 게임의 캐릭터가 먼저다. 게임이 여럿일 때 하나라도 볼 수
    // 없으면 아무것도 더하지 않는다. 반만 있는 목록을 보이지 않기 위해서다. 오류: 지금은 볼 수 없음
    // Busy, 이름을 읽지 못함, 할당 실패.
    Result<void> List(Array<AnimationGraphLiveTarget>& out) noexcept;

    // target의 캐릭터를 visitor에 준다. Reached일 때만 한 번 부른다. target은 Tryout이나 Window다.
    Reach Visit(const AnimationGraphLiveTarget& target, const Visitor& visitor) const noexcept;

    // target의 게임이 멈춰 있는지다. 지금 볼 수 없으면 비어 있다. 다른 창의 미리 보기는 거짓이다.
    // 멈춘 미리 보기는 조작하면 한 번 진행한다.
    Optional<bool> IsPaused(const AnimationGraphLiveTarget& target) const noexcept;

    // 다른 창의 미리 보기가 가려지거나 다른 캐릭터를 따라 하는 동안에도 진행하게 한다. 대상을 보는
    // 동안 프레임마다 부른다. 게임의 캐릭터에는 할 일이 없다.
    void KeepPlaying(const AnimationGraphLiveTarget& target) const noexcept;

    // 멈춰 있는 캐릭터도 한 번 진행하고 그리게 한다. 게임의 캐릭터에는 할 일이 없다. 멈춘 게임은
    // 다시 돌 때 바뀐다.
    void RequestRedraw(const AnimationGraphLiveTarget& target) const noexcept;

    // 도는 게임 가운데 세션의 번호가 가장 큰 것이다. 없거나 지금 볼 수 없으면 0이다.
    uint32 LastSession() const noexcept;

    // target의 도는 그래프들 가운데 창의 그래프가 있는 자리다. target이 다른 창이면 그 창의
    // 그래프가 지금 있는 자리에서 찾는다. 다음에 부를 때까지, target이 사는 동안 쓴다.
    AnimationGraphTracedPlace PlaceOf(const AnimationGraphLiveTarget& target) noexcept;
    // 창의 미리 보기에서 창의 그래프가 있는 자리다.
    AnimationGraphTracedPlace OwnPlace() const noexcept;

private:
    // 캐릭터 하나에서 찾은 창의 그래프다.
    struct Graph {
        SkeletalMeshGraphRole role = SkeletalMeshGraphRole::Main;
        String path;
    };

    Result<void> ListTryout(Array<AnimationGraphLiveTarget>& out) noexcept;
    Result<void> ListEngine(Engine& engine, const ShellTryoutSession& session,
                            Array<AnimationGraphLiveTarget>& out) noexcept;
    Result<void> ListActor(World& world, ObjectHandle actor, const ShellTryoutSession& session,
                           Array<AnimationGraphLiveTarget>& out) noexcept;
    Result<void> ListWindows(Array<AnimationGraphLiveTarget>& out) noexcept;
    // mesh가 재생하는 창의 그래프를 graphs_에 더한다.
    Result<void> FindGraphs(const SkeletalMeshComponent& mesh, SkeletalMeshGraphRole role) noexcept;
    // graphs_마다 from과 같은 대상 하나를 더한다.
    Result<void> AddTargets(const AnimationGraphLiveTarget& from,
                            Array<AnimationGraphLiveTarget>& out) noexcept;

    Allocator& allocator_;
    Args args_;
    // 아래는 다시 쓰려고 둔다.
    AnimationGraphTrace trace_;
    Array<ObjectHandle> actors_;
    Array<ObjectHandle> components_;
    Array<Graph> graphs_;
    // PlaceOf가 만든 경로다.
    String place_;
};

} // namespace rocks::editor
