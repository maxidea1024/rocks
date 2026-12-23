#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/RenderRibbonBatch.h>
#include <Renderer/DrawItemKey.h>
#include <Renderer/ParticleDrawSettings.h>
#include <Renderer/ParticleMaterialOverrides.h>
#include <Renderer/ParticleSort.h>

// 한 프레임의 입자 그리기다(Docs/Design/Renderer 53.13절 FU13·53.13b절). 묶음을 검사하고,
// 값·레코드·정렬 색인·ribbon 구간 목록을 장면 자원 particleData 하나(RGBA32Uint)로 모으고, 묶음의
// pass 항목을 장면의 Particles 행에 싣는다. 그 뒤는 메시와 같은 묶음 함수(InstanceBatches)가
// view·pass마다 그리기를 만든다.
//
// 사용 순서(프레임마다, 렌더 lane):
//   table.Build(packet.particles, settings, maxElements, materials, scene, frame);
//   gpuScene.Update(...);
//   table.SetGpuRows(scene, gpuScene);
//   view마다: table.BeginView(view);  → 묶음 함수가 Indices(draw)를 부른다
//   table.EndFrame();   // packet을 더 읽지 않는다
//   Words()를 올린다.
namespace rocks::render {

class GpuScene;
class RenderMaterialTable;
class RenderScene;

// 색인 목록이 없다는 시작 값이다(입자 번호 = 인스턴스 번호).
inline constexpr uint32 ParticleIdentityIndices = 0xFFFF'FFFFu;

// 검사를 통과한 묶음 하나다. 번호가 DrawItemKey::section이다.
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
    bool translucent = false;
    bool castShadow = false;
    // 머티리얼 매개변수 덮어쓰기(MaterialOverrides의 벌 번호)다. 엔진 기본 머티리얼로 바꿔 그리면
    // 쓰지 않는다.
    uint32 materialSet = NoParticleMaterialSet;
    // 검사한 묶음(packet arena — EndFrame까지)이다.
    const RenderParticleBatch* batch = nullptr;
};

// 정렬·거리 컬링과 ribbon 나눔을 정하는 view다.
struct ParticleSortView {
    Vec3d origin{};
    Vec3d forward = Vec3d(1.0, 0.0, 0.0);
    // 거짓이면 정렬하지 않는다(그림자 view — 컬링은 그대로 한다).
    bool sort = true;
    // RenderView::lodDistanceFactor다(ribbon 나눔 수).
    double lodDistanceFactor = 1.0;
};

// 그리기 하나가 읽는 목록이다. sprite면 입자 색인, ribbon이면 나눔 수와 구간 목록(53.13b절 3)이다.
struct ParticleIndexRange {
    // particleData 안 목록 시작(dword 번호)이다. ParticleIdentityIndices면 목록이 없다.
    uint32 start = ParticleIdentityIndices;
    // 그릴 instance 수다(sprite는 입자, ribbon은 구간의 나눔).
    uint32 count = 0;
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
                                          RenderMaterialTable& materials, RenderScene& scene,
                                          uint64 frame) noexcept;

    // 레코드에 물체의 GPU Scene 행을 적는다(GpuScene::Update 뒤).
    ROCKS_RENDERER_API void SetGpuRows(const GpuScene& gpuScene) noexcept;

    // 다음 Indices가 정렬할 view를 정한다. 색인은 묶음마다 한 번만 만들고, 앞과 값이 같은 view면
    // 그대로 다시 쓴다.
    ROCKS_RENDERER_API void BeginView(const ParticleSortView& view) noexcept;

    // 그리기 하나의 목록이다. count가 0이면 그릴 것이 없다(모두 컬링되었거나 목록을 올릴 자리가
    // 없다). 오류: 할당 실패.
    ROCKS_RENDERER_API Result<ParticleIndexRange> Indices(uint32 draw,
                                                          const RenderScene& scene) noexcept;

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
    // 정렬할 때 묶음의 입자 위치를 카메라 기준으로 읽는 값이다.
    struct ViewIndices {
        uint32 view = 0;
        ParticleIndexRange range;
    };

    const char* BatchViolation(const RenderParticleBatch& batch, const RenderScene& scene,
                               const RenderMaterialTable& materials) const noexcept;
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
    void WriteRecord(const RenderParticleBatch& batch, uint32 recordElement,
                     uint32 tableStart) noexcept;
    void WriteSpriteRecord(const RenderParticleBatch& batch, uint32 recordElement,
                           uint32 cutoutStart) noexcept;
    Result<ParticleIndexRange> SpriteIndices(const ParticleDraw& particle,
                                             const RenderScene& scene) noexcept;
    Result<ParticleIndexRange> RibbonSegments(const ParticleDraw& particle,
                                              const RenderScene& scene) noexcept;
    // 목록 count개(dword)를 particleData 끝에 더할 자리가 있는가다(없으면 센다).
    bool HasListRoom(uint64 count) noexcept;
    float ReadComponent(const RenderParticleBatch& batch, uint32 offset, uint32 component,
                        uint32 particle, float fallback) const noexcept;
    bool IsVisible(const RenderParticleBatch& batch, uint32 particle,
                   const Vec3d& toParticle) const noexcept;

    RenderParticleFrame particles_;
    Array<ParticleDraw> draws_;
    Array<uint32> words_;
    Array<ViewIndices> viewIndices_;
    Array<ParticleSortEntry> entries_;
    Array<ParticleSortEntry> scratch_;
    ParticleMaterialOverrides materialOverrides_;
    // 엔진 기본 머티리얼로 바꿔 그린다고 이미 알린 머티리얼이다.
    Array<RenderMaterialId> substitutedReported_;
    ParticleDrawSettings settings_;
    ParticleSortView view_;
    uint32 viewSerial_ = 0;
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
