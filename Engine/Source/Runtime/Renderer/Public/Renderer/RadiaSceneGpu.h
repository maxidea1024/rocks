#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaSceneTables.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SceneTableBuffer.h>

namespace rocks::render {

class GpuScene;
class RendererRadia;

// Radia 장면 CS다. 옛 쿠킹이면 열리지 않는다. sample은 시험·진단이 쓴다.
struct RadiaSceneShaders {
    PostShaderPass sample;
};

// CS를 연다. 집합에 없으면 비워 두고 NotFound다.
ROCKS_RENDERER_API Result<void> OpenRadiaSceneShaders(Allocator& allocator, ShaderSet& shaders,
                                                      RadiaSceneShaders& out) noexcept;

// 소비 셰이더가 묶는 Radia 장면이다(Radia/RadiaSceneCommon.rsh의 버퍼 다섯과 지형 목록). 그것을
// 준비한 그래프의 pass를 넣는 동안만 쓴다.
struct RadiaSceneBinding {
    GraphBufferView cards;
    GraphBufferView meshCards;
    GraphBufferView pages;
    GraphBufferView cardPages;
    GraphBufferView instances;
    // 카드를 둔 지형의 목록(원소마다 uint 둘 — RadiaHeightfield*)과 그 수다. 비어 있어도 묶을 수
    // 있다.
    GraphBufferView heightfields;
    uint32 heightfieldCount = 0;
    // 번호의 끝이다(빈 번호가 섞여 있다).
    uint32 cardCount = 0;
    uint32 meshCardsCount = 0;
    uint32 pageCount = 0;
    // surface cache atlas 한 변의 texel 수다.
    uint32 atlasSize = 0;
};

// 장면마다의 Radia 표를 갖고 CPU 상태(RendererRadia)를 따라 올린다(Docs/Design/Renderer 37.5f절
// 4.1). RendererGpu가 하나를 갖는다.
//
// 사용 예(장면 pass 앞):
//   (void)radiaScenes.Prepare(frame, renderer.Radia(), *renderer.FindGpuScene(scene), scene);
//   RadiaSceneBinding binding;
//   if (radiaScenes.FindBinding(scene, frame.number, binding)) { ... }
//   radiaScenes.Release(retired);               // 장치를 닫을 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaSceneGpu {
public:
    explicit RadiaSceneGpu(Allocator& allocator) noexcept
        : allocator_(&allocator), scenes_(allocator) {
    }

    RadiaSceneGpu(const RadiaSceneGpu&) = delete;
    RadiaSceneGpu& operator=(const RadiaSceneGpu&) = delete;

    void SetShaders(RadiaSceneShaders&& shaders) noexcept;

    // 장면의 표를 이 그래프에 둔다. Radia가 꺼져 있으면 자원을 모두 놓는다. 오류: 할당·장치 자원
    // 실패(그 그래프에는 binding이 없고, 올리지 못한 것은 다음 프레임에 올린다).
    Result<void> Prepare(const SceneGpuFrame& frame, RendererRadia& radia, const GpuScene& gpuScene,
                         RenderSceneId scene) noexcept;

    // 이 프레임의 Prepare가 준비한 장면이다. 없으면 거짓이다.
    bool FindBinding(RenderSceneId scene, uint64 frameNumber,
                     RadiaSceneBinding& out) const noexcept;

    // 표 대조 CS를 넣는다(시험·진단 — Radia/RadiaSceneSample.rsf). inputs는 표본마다 32 byte,
    // results는 80 byte인 raw view다. 오류: CS나 binding이 없으면 NotFound, count 0이면
    // InvalidArgument.
    Result<void> RecordSample(const SceneGpuFrame& frame, RenderSceneId scene,
                              GraphBufferView inputs, uint32 count,
                              GraphBufferView results) noexcept;

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    struct SceneEntry {
        SceneEntry(Allocator& allocator, RenderSceneId id) noexcept : scene(id), tables(allocator) {
        }

        void Release(Array<RenderHandle>& retired) noexcept;

        RenderSceneId scene;
        RadiaSceneTables tables;
        SceneTableBuffer cards;
        SceneTableBuffer meshCards;
        SceneTableBuffer pages;
        SceneTableBuffer cardPages;
        SceneTableBuffer instances;
        RadiaSceneBinding binding;
        uint64 preparedFrame = NumericLimits<uint64>::Max();
    };

    Result<SceneEntry*> FindOrCreate(RenderSceneId scene) noexcept;

    Allocator* allocator_;
    RadiaSceneShaders shaders_;
    Array<UniquePtr<SceneEntry>> scenes_;
};

} // namespace rocks::render
