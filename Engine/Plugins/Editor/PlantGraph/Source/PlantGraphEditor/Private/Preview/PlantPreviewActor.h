#pragma once

#include "PlantPreviewDraft.h"
#include "PlantPreviewView.h"

#include <World/World.h>

// 미리보기 World에 식물 하나를 놓는다(Docs/Design/Foliage 21.5절).
namespace rocks::plant {

// 줄기는 머티리얼마다, 잎은 메시마다 컴포넌트 하나다. 구간 하나를 바꾸면 컴포넌트의 메시 전체를
// 다시 만들므로 줄기를 구간으로 나누지 않는다. 모자란 컴포넌트는 더하고 남는 것은 비워 둔다.
//
// 사용 예:
//   PlantPreviewActor actor(allocator);
//   if (auto shown = actor.Show(scene->GetWorld(), draft); !shown) { ... }
//   actor.Forget();   // World를 놓기 전에
//
// 스레드: World의 스레드 전용이다. 수명: World가 Forget보다 오래 산다.
class PlantPreviewActor {
public:
    explicit PlantPreviewActor(Allocator& allocator) noexcept
        : trunks_(allocator), leaves_(allocator) {
    }

    PlantPreviewActor(const PlantPreviewActor&) = delete;
    PlantPreviewActor& operator=(const PlantPreviewActor&) = delete;

    // 앞의 식물을 draft로 바꾼다. 줄기의 모양은 옮겨 가므로 draft에는 남지 않는다.
    //
    // 오류: World와 컴포넌트의 오류. 실패하면 앞의 식물과 새 식물이 섞여 있을 수 있다. 다음 Show가
    // 바로잡는다.
    Result<void> Show(World& world, PlantPreviewDraft& draft) noexcept;

    // 줄기와 잎을 켜고 끈다. 그 뒤의 Show도 따른다. 오류: 컴포넌트를 찾지 못함.
    Result<void> SetView(PlantPreviewView view) noexcept;

    // 컴포넌트를 지우지 않고 잊는다.
    void Forget() noexcept;

    // 사람 모형이다. 한 번도 켜지 않았으면 null이다.
    ObjectHandle Person() const noexcept {
        return person_;
    }

    Span<const ObjectHandle> Trunks() const noexcept {
        return trunks_.View();
    }

    Span<const ObjectHandle> Leaves() const noexcept {
        return leaves_.View();
    }

private:
    Result<void> EnsureActor(World& world) noexcept;
    template <class T>
    Result<ObjectHandle> AddPart() noexcept;
    template <class T>
    Result<void> EnsureComponents(Array<ObjectHandle>& components, usize count) noexcept;
    Result<void> ShowTrunk(ObjectHandle component, PlantPreviewTrunk& trunk) noexcept;
    Result<void> ShowLeaves(ObjectHandle component, const PlantPreviewLeaves& leaves) noexcept;

    Result<void> ShowPerson() noexcept;

    World* world_ = nullptr;
    // 보이는 식물의 경계다. 비었으면 사람은 원점 곁에 선다.
    Box<double> plant_{Vec3d(), Vec3d()};
    PlantPreviewView view_ = PlantPreviewView::Final();
    ObjectHandle actor_{};
    ObjectHandle root_{};
    ObjectHandle person_{};
    Array<ObjectHandle> trunks_;
    Array<ObjectHandle> leaves_;
};

} // namespace rocks::plant
