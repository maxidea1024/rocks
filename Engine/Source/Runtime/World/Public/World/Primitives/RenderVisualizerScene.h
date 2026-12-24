#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 시각화 컴포넌트 종류다(Docs/Design/Renderer 39.5e절 RS13d2 — 렌더 장면이 종류마다 단순 요소를
// 만든다).
enum class RenderVisualizerKind : uint8 {
    Arrow,
    DrawFrustum,
    Billboard,
    Box,
    Sphere,
    Capsule,
    // 컴포넌트가 스스로 담는 선과 점이다(PrimitiveComponent::CollectVisualizerLines).
    Lines,
    // 에디터 World의 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.4절). 컴포넌트는 SceneComponent면
    // 된다.
    EditorSprite
};

// 시각화 컴포넌트의 렌더 장면 접점이다(Docs/Design/Renderer 39.5e절 RS13d2c — RenderLightScene과
// 같은 자리). World 모듈은 렌더 장면을 모르므로 시각화 컴포넌트(모양·Arrow·Billboard·DrawFrustum)는
// Render 상태에서 이 접점에 들어가고, 구현(WorldIntegration RenderSceneSubsystem)이 매 프레임
// 컴포넌트 값을 읽어 단순 요소로 보낸다. World::SetRenderVisualizerScene으로 꽂는다. 보통은
// RenderVisualizerSlot이 부른다.
//
// 스레드: World의 게임 스레드 전용이다.
class RenderVisualizerScene {
public:
    virtual ~RenderVisualizerScene() = default;

    // component를 목록에 넣는다. 렌더 연결이 없으면 null handle이다(그리지 않는다). component를
    // 빌리지 않는다(Render 상태 생성 중에 불린다). 오류: 할당 실패.
    virtual Result<SlotHandle> AddVisualizer(ObjectHandle component,
                                             RenderVisualizerKind kind) noexcept = 0;
    // 목록에서 뺀다. 모르는 handle은 무동작이다.
    virtual void RemoveVisualizer(SlotHandle visualizer) noexcept = 0;
};

} // namespace rocks
