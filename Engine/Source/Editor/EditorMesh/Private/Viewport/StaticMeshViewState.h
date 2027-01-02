#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Move.h>
#include <Core/Optional.h>

namespace rocks::editor {

// 정적 메시 viewport에서 켜고 끄는 보기다(Docs/Design/MeshEditor 16.6절 1). 단순 충돌은
// CollisionViewState가 갖는다.
enum class StaticMeshView : uint8 {
    Sockets,
    Vertices,
    Normals,
    Tangents,
    Binormals,
    Pivot,
    Bounds,
    ComplexCollision,
    VertexColors,
    MaterialMasks
};

// 창 하나의 보기 값이다. 처음에는 소켓만 켜져 있다. 저장하지 않고 실행 취소 대상이 아니다. 소유
// 스레드 전용이다.
//
// 사용 예:
//   state.SetOnChanged(Delegate<void()>::CreateLambda([view]() noexcept { view->Redraw(); }));
//   state.Toggle(StaticMeshView::Normals);
//   state.SetUvChannel(Optional<uint32>(0));
class StaticMeshViewState final {
public:
    StaticMeshViewState() noexcept = default;

    StaticMeshViewState(const StaticMeshViewState&) = delete;
    StaticMeshViewState& operator=(const StaticMeshViewState&) = delete;

    bool IsShown(StaticMeshView view) const noexcept {
        return (shown_ & BitOf(view)) != 0;
    }

    // 정점 색과 마스크는 메시의 머티리얼을 바꾸는 보기라 하나를 켜면 다른 하나가 꺼진다.
    void Toggle(StaticMeshView view) noexcept {
        const uint32 materialViews =
            BitOf(StaticMeshView::VertexColors) | BitOf(StaticMeshView::MaterialMasks);
        const uint32 bit = BitOf(view);
        if ((bit & materialViews) != 0) {
            shown_ &= ~(materialViews & ~bit);
        }

        shown_ ^= bit;
        Notify();
    }

    // UV 화면에 펼친 채널이다(없으면 끈 것이다).
    const Optional<uint32>& UvChannel() const noexcept {
        return uvChannel_;
    }

    void SetUvChannel(const Optional<uint32>& channel) noexcept {
        if (uvChannel_ != channel) {
            uvChannel_ = channel;
            Notify();
        }
    }

    // 값이 바뀔 때마다 부른다(하나만). 부르는 동안 다시 걸 수 없다.
    void SetOnChanged(Delegate<void()>&& changed) noexcept {
        changed_ = Move(changed);
    }

private:
    static constexpr uint32 BitOf(StaticMeshView view) noexcept {
        return 1u << static_cast<uint32>(view);
    }

    void Notify() noexcept {
        if (changed_.IsBound()) {
            changed_.Execute();
        }
    }

    uint32 shown_ = BitOf(StaticMeshView::Sockets);
    Optional<uint32> uvChannel_{};
    Delegate<void()> changed_{};
};

} // namespace rocks::editor
