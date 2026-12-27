#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/RenderView.h>

// 장면 W(skinned 메시 — Docs/Design/Renderer 38.5a절 RS12a)다. 세로 기둥(local z 0–120 cm, 단면 40
// cm, 6 마디) 하나를 본 셋(마디 중심 z 20·60·100)으로 skin한다. 같은 pose를 GPU
// skinning(SkinnedMesh)과 CPU skinning(정적 메시)으로 각각 그린 run을 대조한다(두 경로 깊이·장면
// 색, Deferred GBuffer A 법선 — 바닥 판의 그림자 포함). 머티리얼은 둘 다 엔진 기본 머티리얼(섹션
// 머티리얼 없음)이다.
namespace sandbox {

inline constexpr rocks::uint32 SkinnedSceneBones = 3;
inline constexpr rocks::uint32 SkinnedSceneSegments = 6;
inline constexpr double SkinnedSceneHeight = 120.0;
inline constexpr double SkinnedSceneHalfWidth = 20.0;
// 기둥 뚜껑 하나의 index 수다(삼각형 둘). index 순서는 옆면 → 아래 뚜껑 → 위 뚜껑이다(GPU 천 run은
// 끝에서 둘째 뚜껑인 아래 뚜껑을 섹션 0으로 앞에 둔다).
inline constexpr rocks::uint32 SkinnedSceneCapIndexCount = 6;

// run 종류다: GPU skinning(pose), CPU skinning 정적 메시(같은 pose), GPU skinning(pose 없음 —
// bind). velocity run 셋(38.5b절 RS12b)은 첫 프레임에 이전 pose(SkinnedScenePreviousFraction)를
// 보내고 내보내는 프레임의 pose가 다르다: PoseChange는 결정 pose(움직임), PoseTeleport는 결정
// pose teleport(움직이지 않음), PoseHeld는 한 프레임 앞에 결정 pose를 보내고 내보내는 프레임에는
// 보내지 않는다(움직이지 않음).
enum class SkinnedSceneMode : rocks::uint8 {
    GpuPosed,
    CpuPosed,
    GpuBind,
    GpuPoseChange,
    GpuPoseTeleport,
    GpuPoseHeld,
    // morph run(38.5c절 RS12c): morph 메시를 결정 가중치·결정 pose로(GPU), 같은 값을 CPU로
    // morph·skin한 정적 메시, 첫 프레임 이전 가중치·이전 pose → 내보내는 프레임 결정 가중치·결정
    // pose(velocity)다.
    GpuMorph,
    CpuMorph,
    GpuMorphChange,
    // 투명 run(38.5d절 RS12d3): 기둥 section 머티리얼이 M_Translucent인 GPU skinning(결정 pose)과
    // CPU skin 정적 메시다.
    GpuTranslucent,
    CpuTranslucent,
    // 천 run(38.5e절 세부 RS12e3 — MaterialSceneSkinnedCloth.h): GPU 천(영향 하나·다섯 — 천 섹션
    // 메시와 천 갱신, 결정 pose)과 같은 값의 CPU 참조 정적 메시, 이전 천 값 → 결정 천 값 velocity
    // run(영향 하나)이다.
    GpuCloth,
    CpuCloth,
    GpuClothMultiple,
    CpuClothMultiple,
    GpuClothChange
};

// morph 수와 결정·이전 가중치다(38.5c절 RS12c — morph A 가운데 고리 부풂, B 윗면 y 이동).
inline constexpr rocks::uint32 SkinnedSceneMorphCount = 2;
inline constexpr float SkinnedSceneMorphWeights[SkinnedSceneMorphCount] = {0.75f, -0.4f};
inline constexpr float SkinnedScenePreviousMorphWeights[SkinnedSceneMorphCount] = {0.25f, 0.2f};

// morph 항목 하나다(렌더러 RenderMeshDesc::morphEntries 배치 — x morph 번호, y half2(위치 x·y), z
// half2(위치 z·법선 x), w half2(법선 y·z)).
struct SkinnedSceneMorphEntry {
    rocks::uint32 words[4] = {};
};

// 기둥 morph 자료다(정점 순 CSR — offsets는 정점 수 + 1개 prefix).
struct SkinnedSceneMorphData {
    explicit SkinnedSceneMorphData(rocks::Allocator& allocator) noexcept
        : offsets(allocator), entries(allocator) {
    }

    rocks::Array<rocks::uint32> offsets;
    rocks::Array<SkinnedSceneMorphEntry> entries;
};

// velocity run 이전 pose의 결정 pose 대비 비율(각도·이동)이다.
inline constexpr double SkinnedScenePreviousFraction = 0.5;

// 기둥 정점(bind)이다. 영향은 칸 8개(영향 4개 메시는 앞 4칸만 쓴다), 가중치는 byte(합 255)다.
struct SkinnedSceneVertex {
    rocks::Vec3d position;
    rocks::Vec3d normal;
    rocks::Vec3d tangent;
    double u = 0.0;
    double v = 0.0;
    rocks::uint8 bones[8] = {};
    rocks::uint8 weights[8] = {};
};

// 기둥 기하다(삼각형 index는 FrontSign 감김).
struct SkinnedSceneGeometry {
    explicit SkinnedSceneGeometry(rocks::Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator) {
    }

    rocks::Array<SkinnedSceneVertex> vertices;
    rocks::Array<rocks::uint16> indices;
};

// 기둥 기하를 만든다. influences가 8이면 영향마다 가중치를 두 칸(앞·둘째 벌)으로 나눈다.
// frontSign은 앞면 감김 부호다(MaterialSceneSelfTest FrontSign). 오류: 할당 실패면 false.
bool BuildSkinnedSceneGeometry(rocks::uint32 influences, double frontSign,
                               SkinnedSceneGeometry& out) noexcept;

// 기둥 morph 자료를 만든다(geometry 정점 순). 오류: 할당 실패면 false.
bool BuildSkinnedSceneMorphs(const SkinnedSceneGeometry& geometry,
                             SkinnedSceneMorphData& out) noexcept;

// 시험 pose의 skinning 행렬이다(본 0 단위, 본 1 z 40 축 X 25°, 본 2 그 위에 z 80 축 X 30° + y 5
// cm). fraction은 각도·이동 비율이다(1이 결정 pose).
void SkinnedScenePose(double fraction,
                      rocks::render::RenderSkinBone (&bones)[SkinnedSceneBones]) noexcept;

// 정점 index에 morph를 가중 합해 더한 정점이다(위치 += Σ w·d, 법선 = normalize(N + Σ w·dN),
// tangent는 새 법선에 직교화 — 렌더러 SkinnedMeshMorph와 같은 식, half 변화량 그대로).
SkinnedSceneVertex MorphSkinnedSceneVertex(const SkinnedSceneVertex& vertex,
                                           const SkinnedSceneMorphData& morphs, rocks::usize index,
                                           const float (&weights)[SkinnedSceneMorphCount]) noexcept;

// CPU skinning이다(행렬은 float 값 그대로 double로 — GPU와 같은 입력). 법선·tangent는 정규화한다(UE
// SkinTangents).
void SkinSkinnedSceneVertex(const SkinnedSceneVertex& vertex,
                            const rocks::render::RenderSkinBone (&bones)[SkinnedSceneBones],
                            rocks::Vec3d& position, rocks::Vec3d& normal,
                            rocks::Vec3d& tangent) noexcept;

// run readback이다(장면 색 RGBA16Float, 깊이 float, GBuffer A RGB10A2, velocity RG16Float). view는
// 내보낸 프레임의 렌더러 view다(카메라가 고정이라 이전 view와 같다).
struct SkinnedSceneReadback {
    explicit SkinnedSceneReadback(rocks::Allocator& allocator) noexcept
        : forwardColor(allocator), deferredColor(allocator), forwardDepth(allocator),
          deferredDepth(allocator), gbufferA(allocator), forwardVelocity(allocator),
          deferredVelocity(allocator), rays(allocator), raySurface(allocator) {
    }

    bool present = false;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> forwardColor;
    rocks::Array<rocks::uint8> deferredColor;
    rocks::Array<rocks::uint8> forwardDepth;
    rocks::Array<rocks::uint8> deferredDepth;
    rocks::Array<rocks::uint8> gbufferA;
    rocks::Array<rocks::uint8> forwardVelocity;
    rocks::Array<rocks::uint8> deferredVelocity;
    // 광선 추적 장면의 법선 화면(RGBA16Float)이다. 장치가 광선을 쏘지 못하면 비어 있다.
    rocks::Array<rocks::uint8> rays;
    // 히트에서 평가한 셰이딩 법선의 화면(RGBA16Float)이다. 히트의 셰이더가 없으면 비어 있다.
    rocks::Array<rocks::uint8> raySurface;
    // 그 프레임에 정점을 다시 써서 갱신한 BLAS 수다.
    rocks::uint32 updatedGeometries = 0;
    rocks::render::RenderView forwardView;
    rocks::render::RenderView deferredView;
};

using SkinnedSceneCheck = void (*)(bool, const char*) noexcept;

// GPU posed와 CPU posed run이 허용 안이고(이산 판정 경계 비율 상한), 기둥 픽셀과 bind run과 다른
// 픽셀(본이 움직인 자리)이 충분한가를 본다. label은 영향 수 마커다.
void CheckSkinnedScene(const char* label, const SkinnedSceneReadback& gpu,
                       const SkinnedSceneReadback& cpu, const SkinnedSceneReadback& bind,
                       SkinnedSceneCheck check) noexcept;

// velocity run을 CPU 참조와 대조한다(38.5b절 RS12b). 픽셀 중심 광선을 결정 pose로 CPU skin한
// 기둥 삼각형에 쏘아 맞은 삼각형·world 무게중심으로 이전 pose skin 정점을 보간한 점의 UV − 맞은
// 점의 UV가 참조다(moving이 거짓이면 마커). 기둥이 아닌 픽셀은 마커다. 경계(이웃 8 픽셀의 기둥
// 여부가 다름)는 뺀다. columnOrigin은 기둥 인스턴스 위치(world)다. 오류: 기하 할당 실패면 check
// 실패.
// 투명 run 쌍을 대조한다(38.5d절 RS12d3): 두 경로 장면 색이 허용 안(경계 비율 상한)이고, 같은
// pose의 불투명 GPU run(opaque)과 색이 다른 픽셀(투명 기둥이 그려진 자리)이 하한 이상이다.
void CheckSkinnedTranslucent(const char* label, const SkinnedSceneReadback& gpu,
                             const SkinnedSceneReadback& cpu, const SkinnedSceneReadback& opaque,
                             SkinnedSceneCheck check) noexcept;

// morph면 현재·이전 정점에 결정·이전 morph 가중치를 더한다(38.5c절 RS12c).
void CheckSkinnedVelocity(const char* label, const SkinnedSceneReadback& run,
                          rocks::uint32 influences, double frontSign,
                          const rocks::Vec3d& columnOrigin, bool moving, bool morph,
                          rocks::Allocator& allocator, SkinnedSceneCheck check) noexcept;

// 기둥 velocity를 정점 위치로 대조한다(CheckSkinnedVelocity·천 run 공용 — 38.5b절 광선 방식).
// indices는 기둥 삼각형(local 정점 번호 셋씩), current·previous는 정점마다 현재·이전 local
// 위치(cm)다. 픽셀 중심 광선이 맞은 current 삼각형의 무게중심으로 previous를 보간한 점의 투영 차가
// 참조다(moving이 거짓이면 마커). run은 읽힌 readback이어야 한다. 오류: 할당 실패면 check 실패.
void CheckColumnVelocity(const char* label, const SkinnedSceneReadback& run,
                         rocks::Span<const rocks::uint16> indices,
                         rocks::Span<const rocks::Vec3d> current,
                         rocks::Span<const rocks::Vec3d> previous, const rocks::Vec3d& columnOrigin,
                         bool moving, rocks::Allocator& allocator,
                         SkinnedSceneCheck check) noexcept;

} // namespace sandbox
