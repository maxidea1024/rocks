#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/GlobalDistanceFieldClipmaps.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

class DistanceFieldGpu;
class RendererDistanceFields;
struct DistanceFieldBinding;
struct ImportedTexture;
struct TerrainFieldEntry;
struct SceneGpuFrame;
struct GlobalDistanceFieldViewState;

// 전역 거리장 CS들이다(Docs/Design/Renderer 37.5c절 3.3). 옛 쿠킹이면 열리지 않는다(IsOpen 거짓).
struct GlobalDistanceFieldShaders {
    PostShaderPass objects;
    PostShaderPass pageTiles;
    PostShaderPass objectGrid;
    PostShaderPass pages;
    PostShaderPass returnArguments;
    PostShaderPass returnPages;
    PostShaderPass initialize;
    PostShaderPass composite;
    PostShaderPass pageObjects;
    // 지형을 합치는 셋이다(37.5s절).
    PostShaderPass terrainPages;
    PostShaderPass terrainComposite;
    PostShaderPass terrainObjects;
    PostShaderPass mip;
    PostShaderPass mipPropagate;
    // 표본 대조(시험·진단)다.
    PostShaderPass sample;
    PostShaderPass trace;
    bool opened = false;

    bool IsOpen() const noexcept {
        return opened;
    }
};

// CS를 연다. 집합에 하나라도 없으면 비워 두고 NotFound다.
ROCKS_RENDERER_API Result<void>
OpenGlobalDistanceFieldShaders(Allocator& allocator, ShaderSet& shaders,
                               GlobalDistanceFieldShaders& out) noexcept;

// 소비 셰이더가 묶는 view의 전역 거리장이다(DistanceField/GlobalDistanceFieldCommon.rsh의 자원
// 다섯, 텍스처의 짝 샘플러는 bilinear clamp). 그것을 준비한 그래프의 pass를 넣는 동안만 쓴다.
struct GlobalDistanceFieldBinding {
    GraphBufferView clipmaps;
    GraphBufferView pageTable;
    GraphTexture pageAtlas;
    GraphTexture coverageAtlas;
    GraphTexture mip;
    // page마다의 객체 격자다(DistanceField/GlobalDistanceFieldPageObjects.rsh). Radia를 쓰는
    // view에만 있고, 없으면 null이다.
    GraphBufferView pageObjects;
};

// view 하나의 GPU 자원이다(시험·진단의 되읽기). 없으면 모두 null이다.
struct GlobalDistanceFieldHandles {
    RenderHandle pageAtlas;
    RenderHandle coverageAtlas;
    RenderHandle mip;
    RenderHandle pageTable;
    RenderHandle freePages;
    // 객체 격자다. 배치에 없으면 null이다.
    RenderHandle pageObjects;
};

// 전역 거리장의 GPU 자원이다(37.5c절 3.2): view마다 page atlas·page 표·mip을 갖고, CPU 상태
// (GlobalDistanceFieldClipmaps)가 정한 상자만 다시 만든다. RendererGpu가 하나를 갖는다.
//
// 사용 예(DistanceFieldGpu::Prepare 뒤, 장면 pass 앞):
//   (void)globalFields.Prepare(frame, renderer.DistanceFields(), distanceFields, scene);
//   GlobalDistanceFieldBinding binding;
//   if (globalFields.FindBinding(scene, view, binding)) { ... }
//   globalFields.Release(retired);              // 장치를 닫을 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API GlobalDistanceFieldGpu {
public:
    explicit GlobalDistanceFieldGpu(Allocator& allocator) noexcept;
    GlobalDistanceFieldGpu(const GlobalDistanceFieldGpu&) = delete;
    GlobalDistanceFieldGpu& operator=(const GlobalDistanceFieldGpu&) = delete;

    void SetShaders(GlobalDistanceFieldShaders&& shaders) noexcept;

    // 장면에서 이번에 갱신한 view들의 pass를 넣는다. 더는 쓰지 않는 view의 자원을 놓는다. 장면에
    // 거리장 객체도 지형도 없으면 그 view는 binding이 없고, 생기면 처음부터 만든다. 오류: 할당·장치
    // 자원·pass 만들기 실패(그 view는 binding이 없고, 다음 갱신이 처음부터 다시 만든다).
    Result<void> Prepare(const SceneGpuFrame& frame, RendererDistanceFields& fields,
                         const DistanceFieldGpu& objects, RenderSceneId scene) noexcept;

    // 마지막 Prepare가 준비한 view의 전역 거리장이다. 없으면 거짓이다.
    bool FindBinding(RenderSceneId scene, ViewId view,
                     GlobalDistanceFieldBinding& out) const noexcept;

    // 표본 대조 CS를 넣는다(시험·진단 — DistanceField/GlobalDistanceFieldSample.rsf). inputs는
    // 표본마다 16 byte, results는 32 byte인 raw view다. 오류: binding이 없으면 NotFound, count
    // 0이면 InvalidArgument.
    Result<void> RecordSample(const SceneGpuFrame& frame, RenderSceneId scene, ViewId view,
                              GraphBufferView inputs, uint32 count,
                              GraphBufferView results) noexcept;

    // 추적 대조 CS를 넣는다(시험·진단 — DistanceField/GlobalDistanceFieldTraceSample.rsf). inputs는
    // 광선마다 64 byte, results는 32 byte인 raw view다. 오류는 RecordSample과 같다.
    Result<void> RecordTrace(const SceneGpuFrame& frame, RenderSceneId scene, ViewId view,
                             GraphBufferView inputs, uint32 count,
                             GraphBufferView results) noexcept;

    GlobalDistanceFieldHandles Handles(RenderSceneId scene, ViewId view) const noexcept;

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    struct ViewEntry {
        RenderSceneId scene;
        ViewId view;
        GlobalDistanceFieldLayout layout;
        GlobalDistanceFieldHandles handles;
        // graphFrame번째 프레임의 그래프에 있는 자원이다.
        uint64 graphFrame = NumericLimits<uint64>::Max();
        GraphTexture pageAtlas;
        GraphTexture coverageAtlas;
        GraphTexture mip;
        GraphBuffer pageTable;
        GraphBuffer freePages;
        GraphBuffer pageObjects;
        GlobalDistanceFieldBinding binding;
        bool prepared = false;
    };

    // 장면이 view마다 똑같이 주는 것이다.
    struct SceneInputs;
    // clipmap 하나의 층 하나를 만드는 데 쓰는 자원이다.
    struct LayerUpdate;

    ViewEntry* FindEntry(RenderSceneId scene, ViewId view) noexcept;
    void ReleaseEntry(ViewEntry& entry, Array<RenderHandle>& retired) noexcept;
    Result<void> PrepareView(const SceneGpuFrame& frame, GlobalDistanceFieldViewState& state,
                             const GlobalDistanceFieldSettings& settings, const SceneInputs& inputs,
                             ViewEntry& entry) noexcept;
    // 자원을 이 그래프에 둔다. 만든 것을 잃었으면 거짓이다.
    Result<bool> ImportResources(const SceneGpuFrame& frame, ViewEntry& entry) noexcept;
    Result<void> CreateResources(const SceneGpuFrame& frame,
                                 const GlobalDistanceFieldLayout& layout,
                                 ViewEntry& entry) noexcept;
    Result<void> ResetPages(const SceneGpuFrame& frame, const ViewEntry& entry) noexcept;
    Result<void> UpdateLayer(const SceneGpuFrame& frame, const LayerUpdate& update,
                             const ViewEntry& entry) noexcept;
    Result<void> UpdateMip(const SceneGpuFrame& frame, uint32 clipmap,
                           const GlobalDistanceFieldClipmap& placed, ViewEntry& entry) noexcept;
    Result<void> BuildBinding(const SceneGpuFrame& frame, const GlobalDistanceFieldViewState& state,
                              const GlobalDistanceFieldSettings& settings,
                              ViewEntry& entry) noexcept;

    GlobalDistanceFieldShaders shaders_;
    Array<ViewEntry> views_;
    bool shadersMissingReported_ = false;
};

} // namespace rocks::render
