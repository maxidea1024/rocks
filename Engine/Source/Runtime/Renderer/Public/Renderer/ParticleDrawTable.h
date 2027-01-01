#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshParticleBatch.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/RenderRibbonBatch.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/ParticleDrawSettings.h>
#include <Renderer/ParticleMaterialOverrides.h>
#include <Renderer/ParticleMeshLod.h>
#include <Renderer/ParticleSort.h>

// 한 프레임의 입자 그리기다(Docs/Design/Renderer 53.13·53.13b·53.13c절). 묶음을 검사하고,
// 값·레코드·정렬 색인·ribbon 구간 목록을 장면 자원 particleData 하나(RGBA32Uint)로 모으고, 묶음의
// pass 항목을 장면의 Particles 행에 싣는다. 그 뒤는 메시와 같은 묶음 함수(InstanceBatches)가
// view·pass마다 그리기를 만든다.
//
// 사용 순서(프레임마다, 렌더 lane):
//   table.Build(packet.particles, settings, maxElements, meshes, materials, scene, frame);
//   gpuScene.Update(...);
//   table.SetGpuRows(scene, gpuScene);
//   view마다: table.BeginView(view);  → 묶음 함수가 Indices(draw)를 부른다
//   table.EndFrame();   // packet을 더 읽지 않는다
//   Words()를 올린다.
namespace rocks::render {

class GpuScene;
class RenderMaterialTable;
class RenderMeshTable;
class RenderScene;
struct RenderView;

// 색인 목록이 없다는 시작 값이다(입자 번호 = 인스턴스 번호).
inline constexpr uint32 ParticleIdentityIndices = 0xFFFF'FFFFu;

// 검사를 통과한 묶음의 그리기 하나다. mesh 묶음은 (LOD, 섹션)마다 하나이고, 나머지는 묶음마다
// 하나다. 번호가 DrawItemKey::section이다.
struct ParticleDraw {
    uint32 sceneRow = 0;
    RenderMaterialId material;
    // particleData 안 레코드 첫 원소(uint4 번호)다.
    uint32 recordElement = 0;
    uint32 count = 0;
    RenderParticleShape shape = RenderParticleShape::Sprite;
    // sprite의 정점 수(4·8)다.
    uint32 vertexCount = 4;
    // ribbon 단면의 사각형 수(1–MaxRenderRibbonSlicePairs)다.
    uint32 slicePairs = 0;
    // mesh가 그리는 LOD의 메시, 그 섹션 번호, LOD 번호다.
    RenderMeshId mesh;
    uint32 meshSection = 0;
    uint32 meshLod = 0;
    // 함께 쓰는 색인 목록의 번호다(표 안에서만 쓴다).
    uint32 list = 0;
    bool castShadow = false;
    // 머티리얼 매개변수 덮어쓰기(MaterialOverrides의 벌 번호)다. 엔진 기본 머티리얼로 바꿔 그리면
    // 쓰지 않는다.
    uint32 materialSet = NoParticleMaterialSet;
    // 검사한 묶음(packet arena — EndFrame까지)이다.
    const RenderParticleBatch* batch = nullptr;
};

// 모든 LOD의 입자를 넣은 목록의 LOD 값이다.
inline constexpr uint32 ParticleAnyMeshLod = 0xFFFF'FFFFu;

// 정렬·거리 컬링, ribbon 나눔, mesh LOD를 정하는 view다.
struct ParticleSortView {
    Vec3d origin{};
    Vec3d forward = Vec3d(1.0, 0.0, 0.0);
    // 거짓이면 정렬하지 않는다(그림자 view — 컬링은 그대로 한다).
    bool sort = true;
    // RenderView::lodDistanceFactor다(ribbon 나눔 수·mesh LOD).
    double lodDistanceFactor = 1.0;
    // 화면 크기를 재는 투영이다(mesh LOD).
    Mat4d viewToClip = Mat4d::Identity();
    // 차례를 기록할 화면이다(ParticleOrder). null이면 기록하지 않는다(그림자, capture).
    ViewId view{};
};

// 그림자를 보는 화면 view에서 입자의 목록을 정하는 값이다. 깊이만 쓰므로 정렬하지 않고, 거리
// 컬링과 나눔 수는 화면의 카메라로 정한다(53.13절 — UE의 그림자 view도 카메라 view의 원점을
// 지킨다).
ROCKS_RENDERER_API ParticleSortView ShadowParticleSortView(const RenderView& view) noexcept;

// 그리기 하나가 읽는 목록이다. sprite·mesh면 입자 색인, ribbon이면 나눔 수와 구간 목록(53.13b절
// 3)이다.
struct ParticleIndexRange {
    // particleData 안 목록 시작(dword 번호)이다. ParticleIdentityIndices면 목록이 없다.
    uint32 start = ParticleIdentityIndices;
    // 그릴 instance 수다(sprite·mesh는 입자, ribbon은 구간의 나눔).
    uint32 count = 0;
};

// 화면 하나에서 묶음 하나의 입자를 그린 차례다(53.13절 5.4). 시험과 도구가 읽는다.
//
// 사용 예(렌더 lane):
//   renderer.SetRecordsParticleOrder(true);
//   ... ApplyFrame 뒤 ...
//   for (const ParticleOrder& order : renderer.Particles().Orders()) {
//       const Span<const uint32> particles = renderer.Particles().OrderIndices(order);
//       for (uint32 at = 0; at < order.range.count; ++at) {
//           const uint32 particle = order.IsIdentity() ? at : particles[at];
//       }
//   }
struct ParticleOrder {
    // ApplyFrame의 프레임 번호다.
    uint64 frame = 0;
    ViewId view;
    // 입자 행이다.
    RenderInstanceId object;
    // 그 행이 이번 프레임에 준 묶음 가운데 몇 번째인가다(그리지 않은 묶음도 센다).
    uint32 batch = 0;
    // 이 목록이 그리는 메시 LOD다. LOD로 갈리지 않으면 ParticleAnyMeshLod다.
    uint32 meshLod = ParticleAnyMeshLod;
    // 정렬했는가다. 정렬 방식이 None이거나 머티리얼이 순서를 따지지 않으면 거짓이다.
    bool sorted = false;
    ParticleIndexRange range;

    // 색인이 없는가다. 참이면 차례는 0부터 range.count까지다.
    bool IsIdentity() const noexcept {
        return range.start == ParticleIdentityIndices;
    }
};

class ParticleDrawTable {
public:
    ROCKS_RENDERER_API explicit ParticleDrawTable(Allocator& allocator) noexcept;
    ParticleDrawTable(const ParticleDrawTable&) = delete;
    ParticleDrawTable& operator=(const ParticleDrawTable&) = delete;

    ROCKS_RENDERER_API void Clear() noexcept;

    // 묶음을 검사해 레코드·값을 모으고 scene의 Particles 행에 항목을 싣는다. maxElements는 장치
    // typed buffer 원소 수 상한이다. 계약을 어긴 묶음과 상한을 넘는 묶음은 버린다(이유마다 Error나
    // Warning 한 번). 오류: 할당 실패.
    ROCKS_RENDERER_API Result<void> Build(const RenderParticleFrame& particles,
                                          const ParticleDrawSettings& settings, uint32 maxElements,
                                          const RenderMeshTable& meshes,
                                          RenderMaterialTable& materials, RenderScene& scene,
                                          uint64 frame) noexcept;

    // 레코드에 물체의 GPU Scene 행을 적는다(GpuScene::Update 뒤).
    ROCKS_RENDERER_API void SetGpuRows(const GpuScene& gpuScene) noexcept;

    // 다음 Indices가 정렬할 view를 정한다. 색인은 목록마다 한 번만 만들고, 앞과 값이 같은 view면
    // 그대로 다시 쓴다.
    ROCKS_RENDERER_API void BeginView(const ParticleSortView& view) noexcept;

    // 그리기 하나의 목록이다. count가 0이면 그릴 것이 없다(모두 컬링되었거나 목록을 올릴 자리가
    // 없다). 오류: 할당 실패.
    ROCKS_RENDERER_API Result<ParticleIndexRange> Indices(uint32 draw,
                                                          const RenderScene& scene) noexcept;

    // 화면에서 그린 차례를 기록할지다. 기본은 끔이고 다음 Build부터 듣는다. 끄면 비용이 없다.
    void SetRecordsOrder(bool records) noexcept {
        wantsOrders_ = records;
    }

    // 마지막 프레임에 화면마다, 목록마다 하나씩 기록한 차례다(ribbon은 없다). 다음 Build까지
    // 유효하다. 기록할 메모리가 모자랐던 프레임은 비어 있다(Error 한 번).
    Span<const ParticleOrder> Orders() const noexcept {
        return orders_.View();
    }

    // 그린 차례의 입자 번호 order.range.count개다. order.IsIdentity()면 비어 있다. 이번
    // Orders()의 값만 넘긴다.
    ROCKS_RENDERER_API Span<const uint32> OrderIndices(const ParticleOrder& order) const noexcept;

    // packet을 더 읽지 않게 하고 Words를 원소 크기(4 dword)로 채운다. 오류: 할당 실패.
    ROCKS_RENDERER_API Result<void> EndFrame() noexcept;

    Span<const ParticleDraw> Draws() const noexcept {
        return draws_.View();
    }

    // 묶음이 덮어쓴 머티리얼 상수·텍스처다.
    const ParticleMaterialOverrides& MaterialOverrides() const noexcept {
        return materialOverrides_;
    }

    // particleData의 dword들이다(EndFrame 뒤 크기가 4의 배수).
    Span<const uint32> Words() const noexcept {
        return words_.View();
    }

    // 계약을 어겨 버린 묶음과 상한 때문에 버린 묶음의 누적 수다(통계·시험).
    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    uint64 DroppedBatches() const noexcept {
        return droppedBatches_;
    }

private:
    // 색인 목록 하나다. mesh의 섹션들은 목록을 함께 쓰고, 입자마다 LOD를 고르면 LOD마다 따로다.
    struct IndexList {
        uint32 sceneRow = 0;
        const RenderParticleBatch* batch = nullptr;
        // 이 LOD를 고른 입자만 넣는다(AnyMeshLod면 모두).
        uint32 meshLod = 0;
        // 이 목록을 쓰는 그리기 가운데 입자 순서를 따지는 투명이 있다(53.13절 5.3).
        bool sortsTranslucent = false;
        // range를 만든 view다.
        uint32 view = 0;
        // range를 정렬했다.
        bool sorted = false;
        ParticleIndexRange range;
    };

    // 시뮬레이션 공간 위치를 읽는 값이다.
    struct ParticlePositions {
        uint32 offset = RenderParticleNoAttribute;
        Vec4 fallback{};
        bool localSpace = false;
        Vec3d worldOrigin{};
    };

    const char* BatchViolation(const RenderParticleBatch& batch, const RenderScene& scene,
                               const RenderMaterialTable& materials) const noexcept;
    void RecordOrder(const IndexList& list) noexcept;
    // 묶음을 그리기로 펼친다. 그릴 머티리얼이 없으면 아무것도 더하지 않는다. 오류: 할당 실패.
    Result<void> AddDraws(uint32 batch, uint32 recordElement,
                          RenderMaterialTable& materials) noexcept;
    Result<void> AddMeshDraws(uint32 batch, uint32 recordElement,
                              RenderMaterialTable& materials) noexcept;
    // draw의 머티리얼과 덮어쓰기를 정해 더한다(섹션 하나나 묶음 하나).
    Result<void> AddDraw(uint32 batch, ParticleDraw draw, RenderMaterialId own,
                         uint32 firstOverride, uint32 overrideCount,
                         RenderMaterialTable& materials) noexcept;
    Result<void> AddList(uint32 batch, uint32 meshLod) noexcept;
    void ReportViolation(usize batch, const char* reason) noexcept;
    // 묶음이 읽는 속성이 모두 값 배열 안에 있는가다.
    static bool AttributesFit(const RenderParticleBatch& batch, usize floatCount,
                              usize halfCount) noexcept;
    // 값이 올린 구간 안에 있는가다.
    bool ValuesUploaded(const RenderParticleBatch& batch) const noexcept;
    // 그릴 머티리얼이다(대체면 엔진 기본 머티리얼 — 그릴 수 없으면 null id).
    RenderMaterialId ChooseMaterial(usize batch, RenderMaterialId own,
                                    const RenderMaterialTable& materials) noexcept;
    void AppendItems(uint32 draw, const RenderMaterialTable& materials, const RenderScene& scene,
                     Array<DrawItemKey>& items) noexcept;
    // 레코드와, tableStart(dword)부터 그 묶음의 표(cutout 정점이나 ribbon 표)를 쓴다.
    void WriteRecord(const RenderParticleBatch& batch, const RenderScene& scene,
                     uint32 recordElement, uint32 tableStart) noexcept;
    void WriteSpriteRecord(const RenderParticleBatch& batch, uint32 recordElement,
                           uint32 cutoutStart) noexcept;
    // 정렬·컬링한 입자 색인(sprite·mesh)이다.
    Result<ParticleIndexRange> ParticleIndices(IndexList& list, const RenderScene& scene) noexcept;
    Result<ParticleIndexRange> RibbonSegments(const IndexList& list,
                                              const RenderScene& scene) noexcept;
    // 묶음이 LOD 하나를 쓰는 방식에서 지금 view의 LOD다.
    uint32 ObjectMeshLod(const RenderMeshParticleBatch& mesh, uint32 sceneRow,
                         const RenderScene& scene) const noexcept;
    ParticleMeshSphere MeshSphere(const RenderParticleBatch& batch, uint32 particle,
                                  const Mat4d& localToWorld, const Vec3d& position,
                                  const Vec3d& worldOffset) const noexcept;
    // 목록 count개(dword)를 particleData 끝에 더할 자리가 있는가다(없으면 센다).
    bool HasListRoom(uint64 count) noexcept;
    float ReadComponent(const RenderParticleBatch& batch, uint32 offset, uint32 component,
                        uint32 particle, float fallback) const noexcept;
    Vec4 ReadValue(const RenderParticleBatch& batch, uint32 offset, uint32 components,
                   uint32 particle, const Vec4& fallback) const noexcept;
    // intValues의 성분 offset이 value와 같은가다(성분이 없으면 참).
    bool HasTag(const RenderParticleBatch& batch, uint32 offset, int32 value,
                uint32 particle) const noexcept;

    RenderParticleFrame particles_;
    Array<ParticleDraw> draws_;
    Array<uint32> words_;
    Array<IndexList> lists_;
    Array<ParticleSortEntry> entries_;
    Array<ParticleSortEntry> scratch_;
    ParticleMaterialOverrides materialOverrides_;
    // 엔진 기본 머티리얼로 바꿔 그린다고 이미 알린 머티리얼이다.
    Array<RenderMaterialId> substitutedReported_;
    ParticleDrawSettings settings_;
    // Build부터 EndFrame까지다.
    const RenderMeshTable* meshes_ = nullptr;
    ParticleSortView view_;
    uint32 viewSerial_ = 0;
    // 그린 차례의 기록이다(53.13절 5.4). wantsOrders_는 다음 Build부터 recordsOrders_가 된다.
    Array<ParticleOrder> orders_;
    uint64 frame_ = 0;
    bool wantsOrders_ = false;
    bool recordsOrders_ = false;
    bool orderFailureReported_ = false;
    // words_ 안 float·half 값의 시작 dword와 올린 수다.
    uint32 floatStart_ = 0;
    uint32 floatCount_ = 0;
    uint32 halfStart_ = 0;
    uint32 halfCount_ = 0;
    uint64 maxWords_ = 0;
    uint64 contractViolations_ = 0;
    uint64 droppedBatches_ = 0;
    bool capReported_ = false;
};

} // namespace rocks::render
