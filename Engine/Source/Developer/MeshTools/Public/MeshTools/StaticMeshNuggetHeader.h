#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Mesh/StaticMesh/StaticMeshRenderData.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/MeshCookWarning.h>

// 정적 메시 너겟 값 머리다(Docs/Design/MeshAnimationAssets 5.5.2절 10·12 — 쿠킹 처리기가 part 0에
// 쓴다).
namespace rocks {

// 너겟 값 머리(part 0)의 형식 버전이다(배치가 바뀌면 올린다 — 너겟 정체성 버전도 바꾼다). 5: 섹션
// disabled flag(Docs/Design/MeshEditor 5.6절). 6: 섹션 접선 다시 구하기 부호(MeshEditor 8.6절). 7:
// LOD마다의 축소 오차(Docs/Design/MeshAnimationAssets 5.7절). 8: LOD마다 삼각형 묶음 구간
// (Docs/Design/Renderer 36.7.2절). 9: 충돌 삼각형의 UV(Docs/Design/PhysicsModule 14.6절).
inline constexpr uint32 StaticMeshNuggetHeaderVersion = 9;
// 머리의 쿠킹 삼각형 슬롯 표 상한이다(Jolt 메시 재질 한도 — PhysicsModule 7.1.32절 PH7b2b).
inline constexpr uint32 StaticMeshNuggetMaxTriangleSlots = 32;

// 너겟 머리의 물리 쿠킹 형상 크기다(Docs/Design/PhysicsModule 7.1.30절 PH6e3b): convex마다 byte
// 수(0 = 쿠킹하지 못함 — 처리기 경고)와 충돌 삼각형 byte 수(0 = 없음), 충돌 삼각형이 있어야
// 했는지(삼각형 경고 판정 — complex 충돌 메시의 LOD는 적중에서 다시 빌드하지 않는다, PH6e5a). 0이
// 아닌 것만 LOD 값 뒤 부분으로 convex 순서, 삼각형, 삼각형 UV 순으로 실린다.
struct StaticMeshNuggetPhysics {
    explicit StaticMeshNuggetPhysics(Allocator& allocator) noexcept
        : convexBytes(allocator), triangleSlots(allocator) {
    }

    Array<uint64> convexBytes;
    uint64 triangleBytes = 0;
    bool trianglesExpected = false;
    // 쿠킹 삼각형의 압축 재질 번호 → 머티리얼 슬롯 표다(판 4 — PhysicsModule 7.1.32절 PH7b2b).
    Array<uint16> triangleSlots;
    // 충돌 삼각형의 모서리 UV byte 수와 채널 수다(판 9 — 14.6절). 둘 다 0이면 없다.
    uint64 triangleUvBytes = 0;
    uint32 triangleUvChannels = 0;
};

// 사용 예(쿠킹 처리기 — Put 값의 part 0):
//   Array<uint8> head(allocator);
//   if (auto written = WriteStaticMeshNuggetHeader(shape, deviations, warnings, physics, head);
//       !written) {
//       ...
//   }
//
// 너겟 머리(part 0)를 out에 쓴다(out을 비우고 채운다 — little-endian 고정 배치: 버전, LOD 수,
// bounds 상자 6 double·반지름, 경고 수와 (code, lod), LOD마다 축소 오차(float), LOD마다 정점
// 수·data byte 수·stream 구간(위치·tangent 기저·UV 수와 각 UV·색·index 형식·index)·섹션 수와 섹션
// 다섯 정수·다섯 bool·묶음 구간, 물리 convex 수와 convex마다 byte 수·삼각형 byte 수·삼각형 기대
// bool·삼각형 슬롯 수와 슬롯 — 판 4, 삼각형 UV byte 수·채널 수 — 판 9). renderData의 data·
// screenSize는 쓰지 않는다. maxDeviations는 LOD마다의 축소 오차(cm)다(StaticMeshBuildResult
// maxDeviation — 화면 크기는 너겟 밖에서 이 값으로 구한다). 오류: maxDeviations 수가 LOD 수와
// 다름·LOD 수가 StaticMeshMaxLods·convex 수가 CollisionMaxElements를 넘음 InvalidArgument, 할당
// 실패.
ROCKS_MESHTOOLS_API Result<void> WriteStaticMeshNuggetHeader(const StaticMeshRenderData& renderData,
                                                             Span<const float> maxDeviations,
                                                             Span<const MeshCookWarning> warnings,
                                                             const StaticMeshNuggetPhysics& physics,
                                                             Array<uint8>& out) noexcept;

// 너겟 머리를 out(LOD의 data 크기만 rawBytes에 채운다 — id·해시는 비움)·maxDeviations·warnings·
// physics로 읽는다. 오류: 크기·버전(옛 판 포함)·수 상한·열거·bool·오차(음수·비유한) 값이 맞지 않음
// CorruptData(적중을 미적중으로 다룬다), 할당 실패.
ROCKS_MESHTOOLS_API Result<void>
ReadStaticMeshNuggetHeader(Span<const uint8> bytes, StaticMeshRenderData& out,
                           Array<float>& maxDeviations, Array<MeshCookWarning>& warnings,
                           StaticMeshNuggetPhysics& physics) noexcept;

} // namespace rocks
