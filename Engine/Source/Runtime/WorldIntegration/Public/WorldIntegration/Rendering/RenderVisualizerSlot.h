#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 시각화 컴포넌트 종류다(Docs/Design/Renderer 39.5e절 RS13d2 — 렌더 장면이 종류마다 단순 요소를
// 만든다).
enum class RenderVisualizerKind : uint8 {
    Arrow,
    DrawFrustum,
    Billboard
};

// 시각화 컴포넌트(ArrowComponent·DrawFrustumComponent·BillboardComponent)가 Render 상태로 갖는 렌더
// 장면 항목이다. Create는 World의 RenderSceneSubsystem 목록에 넣고(Subsystem·연결이 없으면 빈
// 항목), Destroy는 뺀다(빈 항목이면 무동작).
//
// 사용 예(컴포넌트 Render 상태):
//   // CreateSystemState(Render)
//   return visualizer_.Create(GetWorld(), Handle(), RenderVisualizerKind::Arrow);
//   // DestroySystemState(Render)
//   visualizer_.Destroy(HasWorld() ? &GetWorld() : nullptr);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLDINTEGRATION_API RenderVisualizerSlot {
public:
    // 오류: 목록 할당 실패.
    Result<void> Create(World& world, ObjectHandle component, RenderVisualizerKind kind) noexcept;
    void Destroy(World* world) noexcept;

    bool IsEmpty() const noexcept {
        return slot_.IsNull();
    }

private:
    SlotHandle slot_;
};

} // namespace rocks
