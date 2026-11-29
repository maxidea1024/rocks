#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>

// 장면 변경 목록이다(Docs/Design/Renderer 22.2·22.3절, 4.2절). 게임 lane이 프레임마다 프레임
// arena에 만들어 프레임 packet으로 넘긴다. 렌더러의 적용 순서는 멤버 순서와 같다: 메시 추가 →
// 인스턴스 제거 → 인스턴스 추가 → 변환 갱신 → 플래그 갱신 → 메시 제거. 같은 목록 안 같은 id 명령은
// 목록 순서다.
//
// 변환은 행 벡터 p·M(cm)이다(UE와 같다 — Renderer 1절).
namespace rocks::render {

// 인스턴스 종류다(종류마다 렌더러 처리기 — 4.2절). RS0은 정적 메시만이다.
enum class RenderInstanceKind : uint8 {
    StaticMesh = 0
};

// 인스턴스 플래그 비트다.
enum RenderInstanceFlagBits : uint32 {
    // 그림자를 드리운다.
    RenderInstanceCastShadow = 1u << 0,
    // 움직일 수 있다(정적 조명 대상 아님).
    RenderInstanceMovable = 1u << 1,
    // 그린다(끄면 장면에 남고 그리지 않는다).
    RenderInstanceVisible = 1u << 2
};

struct RenderInstanceDesc {
    RenderInstanceKind kind = RenderInstanceKind::StaticMesh;
    RenderMeshId mesh;
    Mat4d localToWorld;
    // actor world 위치(cm — UE ActorWorldPosition)다.
    Vec3d actorWorldPosition;
    uint32 flags = RenderInstanceVisible;
    // 최대 그리기 거리(cm — bounds 원점과 카메라 거리, 0 = 무한)다.
    double maxDrawDistance = 0.0;
};

struct RenderMeshAdd {
    RenderMeshId id;
    RenderMeshDesc desc;
};

struct RenderInstanceAdd {
    RenderInstanceId id;
    RenderInstanceDesc desc;
};

// 변환 갱신이다. teleport면 이전 변환을 새 값으로 리셋한다(velocity 0 — 4.2절).
struct RenderInstanceTransform {
    RenderInstanceId id;
    Mat4d localToWorld;
    Vec3d actorWorldPosition;
    bool teleport = false;
};

struct RenderInstanceFlagsUpdate {
    RenderInstanceId id;
    uint32 flags = 0;
};

struct SceneChangeList {
    Span<const RenderMeshAdd> meshAdds;
    Span<const RenderInstanceId> removes;
    Span<const RenderInstanceAdd> adds;
    Span<const RenderInstanceTransform> transforms;
    Span<const RenderInstanceFlagsUpdate> flagUpdates;
    Span<const RenderMeshId> meshRemoves;
};

} // namespace rocks::render
