#pragma once

#include "MaterialSceneSkinned.h"

#include <Cloth/ClothRenderVertex.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMapping.h>
#include <RenderData/RenderSkinBone.h>

// 장면 W 천 run(Docs/Design/Renderer 38.5e절 세부 RS12e3 — 천 CX8b3)의 자료다. 기둥 정점 자체를
// 시뮬레이션 메시로 쓰는 손 매핑, 결정·이전 시뮬레이션 값, CPU 참조(ApplyClothToRenderVertices)를
// 만든다. 렌더러 run(GPU 천)과 정적 메시 run(CPU 참조)이 같은 값을 쓴다.
namespace sandbox {

// 천 run이 쓰는 기둥 영향 수다(영향 4 변종에서만 돈다).
inline constexpr rocks::uint32 SkinnedSceneClothInfluences = 4;

// 천 run 종류다: 영향 하나(blend 1)와 영향 다섯(가중 평균·정적 비율, blend 0.75).
enum class SkinnedSceneClothKind : rocks::uint8 {
    Single,
    Multiple
};

// 시뮬레이션 결과 하나다(천 공간 위치·법선과 천 공간 → 컴포넌트 변환).
struct SkinnedSceneClothState {
    explicit SkinnedSceneClothState(rocks::Allocator& allocator) noexcept
        : positions(allocator), normals(allocator) {
    }

    rocks::Array<rocks::Vec3> positions;
    rocks::Array<rocks::Vec3> normals;
    rocks::Transform clothToLocal;
};

// 천 run 자료다. mappings는 정점마다 influenceCount개(정점 순)이고 mappingBytes는 그 64 byte
// 배치(렌더러 매핑 버퍼)다. current는 결정 값, previous는 velocity run의 이전 값이다.
struct SkinnedSceneCloth {
    explicit SkinnedSceneCloth(rocks::Allocator& allocator) noexcept
        : mappings(allocator), mappingBytes(allocator), current(allocator), previous(allocator) {
    }

    rocks::uint32 influenceCount = 0;
    float blendWeight = 1.0f;
    rocks::uint32 requiredSimVertices = 0;
    rocks::Array<rocks::ClothRenderMapping> mappings;
    rocks::Array<rocks::uint8> mappingBytes;
    SkinnedSceneClothState current;
    SkinnedSceneClothState previous;
};

// geometry(영향 4 기둥)의 천 run 자료를 만든다(RS12e3 세부 — 천 정점은 bind z ≥ 80 cm, 시뮬레이션
// 정점은 기둥 정점 전부). 오류: 할당 실패면 false.
bool BuildSkinnedSceneCloth(const SkinnedSceneGeometry& geometry, SkinnedSceneClothKind kind,
                            SkinnedSceneCloth& out) noexcept;

// 결정 pose CPU skin 결과에 cloth의 현재(previous가 거짓) 또는 이전 시뮬레이션 값을 얹은 렌더
// 정점을 out에 쓴다(정점 순 — CPU 참조). 오류: 할당 실패·ApplyClothToRenderVertices 실패면 false.
bool DeformSkinnedSceneCloth(const SkinnedSceneGeometry& geometry, const SkinnedSceneCloth& cloth,
                             bool previous, rocks::Array<rocks::ClothRenderVertex>& out) noexcept;

// 천 공간 → 컴포넌트 변환의 렌더러 열 셋이다(ToMatrix 행 벡터 affine). CX8c 컴포넌트 경로
// WorldIntegration RenderClothUpdateBuild.cpp ClothRenderColumns와 같은 변환이다 — 한쪽을 바꾸면
// 다른 쪽도 함께 바꾼다.
rocks::render::RenderSkinBone SkinnedSceneClothColumns(const rocks::Transform& transform) noexcept;

// 천 velocity run(RS12e3)을 CPU 참조 이전·현재 위치의 광선 대조로 본다(38.5b절 방식 —
// CheckColumnVelocity). moving이 거짓이면 velocity가 쓰이지 않아야 한다(같은 값 갱신). kind는
// 영향 수다. 오류: 자료 할당 실패면 check 실패.
void CheckSkinnedClothVelocity(const char* label, const SkinnedSceneReadback& run,
                               SkinnedSceneClothKind kind, double frontSign,
                               const rocks::Vec3d& columnOrigin, bool moving,
                               rocks::Allocator& allocator, SkinnedSceneCheck check) noexcept;

} // namespace sandbox
