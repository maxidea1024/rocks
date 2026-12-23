#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/DistanceFieldSettings.h>
#include <Renderer/ElementRangeAllocator.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::graphics {
class Device;
}

namespace rocks::render {

class MeshDistanceFieldStreaming;
class PipelineCache;
class RendererDistanceFields;
class RenderGraph;

// 이 장치의 거리장 능력이다(Docs/Design/Renderer 37.5b절 RDD16): OpenGL이 아니고 R8Unorm 3D
// 텍스처를 쓰고 선형 보간할 수 있으며 atlas 한 층이 들어간다.
ROCKS_RENDERER_API DistanceFieldCaps DistanceFieldCapsOf(const graphics::Device& device) noexcept;

// 거리장 CS들이다. 옛 쿠킹이면 열리지 않는다(IsOpen 거짓). sample과 trace는 시험·진단이 쓴다.
struct DistanceFieldShaders {
    PostShaderPass upload;
    PostShaderPass copy;
    PostShaderPass sample;
    PostShaderPass trace;

    bool IsOpen() const noexcept {
        return upload.map != nullptr && copy.map != nullptr;
    }
};

// CS를 연다. 집합에 없으면 비워 두고 NotFound다.
ROCKS_RENDERER_API Result<void> OpenDistanceFieldShaders(Allocator& allocator, ShaderSet& shaders,
                                                         DistanceFieldShaders& out) noexcept;

// 소비 셰이더가 묶는 장면 거리장이다(DistanceField/DistanceFieldSceneCommon.rsh의 자원 넷). 그것을
// 준비한 그래프의 pass를 넣는 동안만 쓴다.
struct DistanceFieldBinding {
    GraphBufferView objects;
    GraphBufferView assets;
    GraphBufferView indirection;
    GraphTexture atlas;
    uint32 objectCount = 0;
};

// 갱신 하나의 장치와 그래프다.
struct DistanceFieldGpuFrame {
    graphics::Device& device;
    RenderHandleTable& handles;
    RenderGraph& graph;
    PipelineCache& cache;
    ShaderSet& shaders;
    Array<RenderHandle>& retired;
    // 렌더러 프레임 번호다. 같은 번호의 장면들은 한 그래프에 있다.
    uint64 number = 0;
};

// 거리장의 GPU 자원이다(37.5b절 3.4): 렌더러에 하나인 atlas·에셋 표·칸 값과, 장면마다의 객체 표를
// 갖고 CPU 상태(RendererDistanceFields)를 따라 올린다. RendererGpu가 하나를 갖는다.
//
// 사용 예(장면 pass 앞):
//   (void)distanceFields.Prepare(frame, renderer.DistanceFields(), scene);
//   DistanceFieldBinding binding;
//   if (distanceFields.FindBinding(scene, binding)) { ... }
//   distanceFields.Release(retired);            // 장치를 닫을 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API DistanceFieldGpu {
public:
    explicit DistanceFieldGpu(Allocator& allocator) noexcept;
    DistanceFieldGpu(const DistanceFieldGpu&) = delete;
    DistanceFieldGpu& operator=(const DistanceFieldGpu&) = delete;

    void SetShaders(DistanceFieldShaders&& shaders) noexcept;

    // 장면의 자원을 이 그래프에 둔다. 렌더러 프레임의 첫 장면에서 스트리밍을 갱신하고 atlas와 두
    // 표를 올린다. 거리장이 꺼져 있으면 자원을 모두 놓는다. 오류: 할당·장치 자원·pass 만들기
    // 실패(그 그래프에는 binding이 없고, 올리지 못한 것은 다음 프레임에 올린다).
    Result<void> Prepare(const DistanceFieldGpuFrame& frame, RendererDistanceFields& fields,
                         RenderSceneId scene) noexcept;

    // 마지막 Prepare가 준비한 장면의 거리장이다. 없으면 거짓이다.
    bool FindBinding(RenderSceneId scene, DistanceFieldBinding& out) const noexcept;

    // 표본 대조 CS를 넣는다(시험·진단 — DistanceField/DistanceFieldSample.rsf). inputs·results는
    // 표본마다 32 byte인 raw view다. 오류: CS나 binding이 없으면 NotFound, count 0이면
    // InvalidArgument.
    Result<void> RecordSample(const DistanceFieldGpuFrame& frame, RenderSceneId scene,
                              GraphBufferView inputs, uint32 count,
                              GraphBufferView results) noexcept;

    // 추적 대조 CS를 넣는다(시험·진단 — DistanceField/DistanceFieldTraceSample.rsf). inputs는
    // 광선마다 48 byte, results는 32 byte인 raw view다. 오류는 RecordSample과 같다.
    Result<void> RecordTrace(const DistanceFieldGpuFrame& frame, RenderSceneId scene,
                             GraphBufferView inputs, uint32 count,
                             GraphBufferView results) noexcept;

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(Array<RenderHandle>& retired) noexcept;

    // atlas handle과 깊이(brick 단위)다(시험·진단). 자원이 없으면 null과 0이다.
    RenderHandle Atlas() const noexcept {
        return atlas_;
    }

    uint32 AtlasDepth() const noexcept {
        return atlasDepth_;
    }

private:
    // 2의 거듭제곱으로 느는 표 버퍼다.
    struct TableBuffer {
        RenderHandle handle;
        uint64 capacityBytes = 0;
    };

    struct SceneEntry {
        RenderSceneId scene;
        TableBuffer objects;
        GraphBufferView view;
        uint32 objectCount = 0;
        uint64 preparedFrame = NumericLimits<uint64>::Max();
    };

    struct TableUpload {
        Span<const uint8> bytes;
        Span<const ElementRange> dirty;
        // dirty 구간 단위의 byte 수다.
        uint32 strideBytes = 0;
        graphics::PixelFormat format = graphics::PixelFormat::Unknown;
        const char* name = "";
        // 구간과 상관없이 모두 올린다.
        bool all = false;
    };

    Result<void> PrepareShared(const DistanceFieldGpuFrame& frame,
                               MeshDistanceFieldStreaming& streaming) noexcept;
    Result<void> PrepareAtlas(const DistanceFieldGpuFrame& frame, uint32 depth) noexcept;
    Result<void> UploadBricks(const DistanceFieldGpuFrame& frame,
                              const MeshDistanceFieldStreaming& streaming) noexcept;
    Result<void> UploadTable(const DistanceFieldGpuFrame& frame, TableBuffer& table,
                             const TableUpload& upload) noexcept;
    Result<GraphBufferView> ImportTable(const DistanceFieldGpuFrame& frame,
                                        const TableBuffer& table,
                                        const TableUpload& upload) noexcept;
    void ReportSettled(const MeshDistanceFieldStreaming& streaming) noexcept;

    Allocator* allocator_;
    DistanceFieldShaders shaders_;
    RenderHandle atlas_;
    uint32 atlasDepth_ = 0;
    TableBuffer assets_;
    TableBuffer indirection_;
    Array<SceneEntry> scenes_;
    // 이번 그래프의 자원이다.
    GraphTexture graphAtlas_;
    GraphBufferView graphAssets_;
    GraphBufferView graphIndirection_;
    uint64 preparedFrame_ = NumericLimits<uint64>::Max();
    // 두 표를 구간과 상관없이 다시 올려야 한다(atlas를 잃었다).
    bool tablesStale_ = false;
    bool shadersMissingReported_ = false;
    bool tableTooLargeReported_ = false;
    // 마지막으로 알린 다 올라온 상태다.
    uint32 reportedAssets_ = 0;
    uint32 reportedBricks_ = 0;
};

} // namespace rocks::render
