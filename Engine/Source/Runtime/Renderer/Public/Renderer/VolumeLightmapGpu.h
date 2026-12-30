#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/VolumeLightmapLayout.h>
#include <Renderer/VolumeLightmapUploadPlan.h>
#include <RendererShaders/VolumeLightmapShaderTypes.h>

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::render {

class RenderGraph;
class RenderVolumeLightmapTable;

// 볼륨 라이트맵 CS다. ambient 형식의 번호는 VolumeLightmapAmbientFormat이다. 셰이더 집합에 없는
// 것은 map이 null이다.
struct VolumeLightmapShaders {
    PostShaderPass upload[VolumeLightmapAmbientFormatCount];
    PostShaderPass copy[VolumeLightmapAmbientFormatCount];
    PostShaderPass indirection;

    bool IsOpen(VolumeLightmapAmbientFormat format) const noexcept {
        const uint32 index = static_cast<uint32>(format);
        return upload[index].map != nullptr && copy[index].map != nullptr &&
               indirection.map != nullptr;
    }
};

// 집합에 있는 CS를 모두 연다. 없는 것은 비워 둔다(볼륨을 받을 때 알린다). 오류: 자원 map을 만들지
// 못함, 할당 실패.
ROCKS_RENDERER_API Result<void> OpenVolumeLightmap(Allocator& allocator, ShaderSet& shaders,
                                                   VolumeLightmapShaders& out) noexcept;

// 이 장치와 셰이더 집합이 쓸 ambient 형식을 고른다. RG11B10Ufloat을 먼저 본다. 쓸 수 없으면
// 거짓이고 reason은 이유(영어 상수)다.
ROCKS_RENDERER_API bool SelectVolumeLightmapAmbientFormat(const graphics::Device& device,
                                                          const VolumeLightmapShaders& shaders,
                                                          VolumeLightmapAmbientFormat& out,
                                                          const char*& reason) noexcept;

ROCKS_RENDERER_API graphics::PixelFormat
VolumeLightmapAmbientPixelFormat(VolumeLightmapAmbientFormat format) noexcept;

// 장면 하나의 볼륨 라이트맵 통계다.
struct VolumeLightmapStats {
    // 쓰는 벽돌 자리와 빈 자리, 아직 올리지 않은 벽돌의 수다.
    uint32 bricks = 0;
    uint32 freeSlots = 0;
    uint32 pendingBricks = 0;
    // 켜진 조각의 수와, 그 가운데 스트리밍 셀의 조각 수다.
    uint32 usedParts = 0;
    uint32 usedCellParts = 0;
    // 텍스처 두 장의 byte다.
    uint64 textureBytes = 0;
};

// 장면 하나의 볼륨 라이트맵 텍스처 두 장이다(Docs/Design/Renderer 30.6.10절 RS7e4). 테이블
// (RenderVolumeLightmapTable)의 계획을 그래프에 기록하고, 그래프가 실행된 뒤에 확정한다. 실패한
// 프레임의 일은 다음 프레임에 다시 기록한다.
//
// 스레드: 렌더 lane 전용이다.
//
// 사용 예(프레임마다 — RendererGpu가 부른다):
//   gpu.Prepare(device, handles, shaders, table, maxUploadKib);   // 장면을 적용한 뒤
//   gpu.Record(graph, cache, shaderSet, shaders, retired);        // 읽는 pass보다 먼저
//   auto executed = graph.Execute();
//   gpu.Finish(executed.IsOk(), table, retired);
class ROCKS_RENDERER_API VolumeLightmapGpu {
public:
    explicit VolumeLightmapGpu(Allocator& allocator) noexcept;

    VolumeLightmapGpu(const VolumeLightmapGpu&) = delete;
    VolumeLightmapGpu& operator=(const VolumeLightmapGpu&) = delete;

    // 이번 프레임의 계획을 세운다. 장치나 셰이더 집합이 텍스처를 쓰지 못하면 올리는 중인 볼륨을
    // Unsupported로, 확정한 텍스처를 잃었으면 모든 볼륨을 DependencyFailed로 거부한다. 오류: 할당
    // 실패.
    Result<void> Prepare(const graphics::Device& device, const RenderHandleTable& handles,
                         const VolumeLightmapShaders& shaders, RenderVolumeLightmapTable& table,
                         uint32 maxUploadKib) noexcept;

    // Prepare의 계획을 그래프에 기록한다: 늘리기 복사 → 벽돌 쓰기 → 색인. 놓을 handle을 retired에
    // 붙인다. 오류: 그래프·파이프라인 오류(다음 프레임에 다시 기록한다).
    Result<void> Record(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaderSet,
                        const VolumeLightmapShaders& shaders,
                        Array<RenderHandle>& retired) noexcept;

    // 그래프를 실행한 뒤 부른다. executed가 참이면 기록한 일을 확정하고 다 올라간 볼륨을 Ready로
    // 게시한다. 거짓이면 이번에 만든 텍스처를 버린다.
    void Finish(bool executed, RenderVolumeLightmapTable& table,
                Array<RenderHandle>& retired) noexcept;

    // 텍스처를 놓는다(장면을 없앨 때).
    void Release(Array<RenderHandle>& retired) noexcept;

    // 이번 그래프의 두 텍스처다(Record 뒤부터 그 그래프 안에서만 유효하다). 볼륨이 없으면 null이다.
    GraphTexture GraphStack() const noexcept {
        return graphStack_;
    }

    GraphTexture GraphAmbient() const noexcept {
        return graphAmbient_;
    }

    // 확정한 텍스처다(시험 readback). 볼륨이 없으면 null이다.
    RenderHandle Stack() const noexcept {
        return resident_.stack;
    }

    RenderHandle Ambient() const noexcept {
        return resident_.ambient;
    }

    const VolumeLightmapLayout& Layout() const noexcept {
        return resident_.layout;
    }

    VolumeLightmapAmbientFormat AmbientFormat() const noexcept {
        return ambientFormat_;
    }

    VolumeLightmapStats Stats(const RenderVolumeLightmapTable& table) const noexcept;

private:
    struct Textures {
        RenderHandle stack;
        RenderHandle ambient;
        VolumeLightmapLayout layout;

        bool IsNull() const noexcept {
            return stack.IsNull() && ambient.IsNull();
        }
    };

    static void Retire(Textures& textures, Array<RenderHandle>& retired) noexcept;
    Result<void> CreateTextures(RenderGraph& graph) noexcept;
    Result<void> RecordCopy(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaderSet,
                            const VolumeLightmapShaders& shaders) noexcept;
    Result<void> RecordUpload(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaderSet,
                              const VolumeLightmapShaders& shaders,
                              const VolumeLightmapBrickUpload& upload) noexcept;
    Result<void> RecordIndirection(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaderSet,
                                   const VolumeLightmapShaders& shaders) noexcept;

    VolumeLightmapUploadPlan plan_;
    // 확정한 텍스처, 이번 그래프가 새로 만들어 아직 확정하지 않은 텍스처, 내용을 잃어 다음 Record가
    // 놓을 텍스처다.
    Textures resident_;
    Textures recorded_;
    Textures lost_;
    GraphTexture graphStack_;
    GraphTexture graphAmbient_;
    VolumeLightmapAmbientFormat ambientFormat_ = VolumeLightmapAmbientFormat::R11g11b10f;
    // 확정할 일을 기록했는가다(Finish가 내린다).
    bool isRecorded_ = false;
};

} // namespace rocks::render
