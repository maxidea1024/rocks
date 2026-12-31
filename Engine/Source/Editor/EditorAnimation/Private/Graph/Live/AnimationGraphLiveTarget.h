#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <WorldIntegration/Components/SkeletalMeshGraphRole.h>

namespace rocks::editor {

class AnimationGraphWindow;

enum class AnimationGraphLiveTargetKind : uint8 {
    // 보이지 않는다.
    None,
    // 이 창의 미리 보기 캐릭터다.
    Preview,
    // 편집기에서 도는 게임의 캐릭터다.
    Tryout,
    // 이 그래프를 부르는 그래프를 연 다른 창의 미리 보기다.
    Window
};

// 그래프 창이 실행 상태를 보일 대상이다(Docs/Design/AnimationGraph 26.5, 26.6절). 툴바의 콤보로
// 고른다. 게임이나 창은 먼저 사라질 수 있으므로 포인터로 기억하지 않는다. 이름은 게임의 pool에 있는
// 것을 글로 옮겨 둔다.
struct AnimationGraphLiveTarget {
    static constexpr int32 OnePlayer = -1;

    explicit AnimationGraphLiveTarget(
        Allocator& allocator,
        AnimationGraphLiveTargetKind shown = AnimationGraphLiveTargetKind::None) noexcept
        : kind(shown), name(allocator), outer(allocator), path(allocator) {
    }

    // 오류: 할당 실패.
    Result<AnimationGraphLiveTarget> Clone() const noexcept;

    // 같은 캐릭터의 같은 그래프인지다. 다시 시작한 게임의 캐릭터는 다른 대상이다.
    bool IsSame(const AnimationGraphLiveTarget& other) const noexcept;
    // 다시 시작한 게임에서 같은 대상으로 볼 것인지다: 플레이어, 이름, 경로가 같다. 이름은
    // 대소문자를 가리지 않는다.
    bool IsNamedLike(const AnimationGraphLiveTarget& other) const noexcept;

    // Window에서 볼 것의 경로 가운데 그 창의 그래프 안쪽 부분이다. isInside가 거짓이면 뜻이 없다.
    StringView InnerPath() const noexcept;

    // 화면에 보일 이름이다: "Hero_2 / Body / Upper". 바깥 그래프를 재생하는 창이면 "AG_Aim (in
    // AG_Hero) / Upper"다. 플레이어가 여럿인 게임이면 앞에 Outliner와
    // 같은 번호가 붙는다. Tryout과 Window에만 있다. 나머지는 빈 Text다. 할당에 실패하면 이름만
    // 보인다.
    Text Label(Allocator& allocator) const noexcept;

    AnimationGraphLiveTargetKind kind = AnimationGraphLiveTargetKind::None;
    SkeletalMeshGraphRole role = SkeletalMeshGraphRole::Main;
    // Tryout이면 그 게임의 세션(ShellTryoutSession::id)과 캐릭터의 컴포넌트다. 컴포넌트는 세션이
    // 같을 때만 푼다.
    uint32 session = 0;
    ObjectHandle component{};
    // 플레이어가 여럿인 게임의 플레이어 번호(ShellTryoutSession::player)다. 하나면 OnePlayer다.
    int32 player = OnePlayer;
    // Window면 그 창이다.
    WeakPtr<AnimationGraphWindow> window;
    // Tryout이면 "Hero_2 / Body", Window면 그 창의 그래프 이름이다.
    String name;
    // Window면 그 창의 미리 보기가 재생하는 바깥 그래프의 이름이다(27.5절). 없으면 비어 있다.
    String outer;
    // role의 그래프들 가운데 볼 것의 경로다(AnimationTracedGraph::path). 가장 바깥이면 비어 있다.
    String path;
    // Window에서 볼 것이 그 창의 그래프이거나 그 안에 있는지다. 그 창이 바깥 그래프를 바꾸면 경로의
    // 앞부분이 달라지므로 안쪽 부분으로 다시 찾는다.
    bool isInside = false;
    // isInside면 path에서 그 창의 그래프까지의 byte 수다. 뒤에 구분자가 더 있을 수 있다.
    uint32 outerBytes = 0;
};

} // namespace rocks::editor
