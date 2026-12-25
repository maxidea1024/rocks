#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderIds.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>
#include <Renderer/RadiaSettings.h>

namespace rocks::render {

class RadiaScene;
class RendererRadia;
struct SceneGpuFrame;

// 임시 캡처 atlas의 색 대상 형식이다(37.5g절 3.1의 대상 0–2).
inline constexpr uint32 RadiaCaptureColorCount = 3;
inline constexpr graphics::PixelFormat RadiaCaptureColorFormats[RadiaCaptureColorCount] = {
    graphics::PixelFormat::RGBA8Unorm, graphics::PixelFormat::RGBA8Unorm,
    graphics::PixelFormat::RG11B10Ufloat};

// 페이지를 옮기는 VS·PS다(자원 지도는 PS의 것과 같다). 엔진 집합에 없으면 IsOpen이 거짓이다.
struct RadiaSurfaceShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    PostShaderPass pixel;

    bool IsOpen() const noexcept {
        return pixel.map != nullptr;
    }
};

// 엔진 집합에서 연다. 집합에 없으면 비워 두고 NotFound다.
ROCKS_RENDERER_API Result<void> OpenRadiaSurfaceShaders(Allocator& allocator, ShaderSet& shaders,
                                                        RadiaSurfaceShaders& out) noexcept;

// 카드를 그린 임시 캡처 atlas다. colors의 순서는 RadiaCaptureColorFormats와 같다.
struct RadiaCaptureTargets {
    GraphTexture colors[RadiaCaptureColorCount];
    GraphTexture depth;
};

// 장면의 surface cache atlas다(해독은 Radia/RadiaSurfaceCommon.rsh). 그것을 준비한 그래프의 pass를
// 넣는 동안만 쓴다.
struct RadiaSurfaceBinding {
    // 카드 앞면이 0인 깊이다. 1은 표면이 없다.
    GraphTexture depth;
    GraphTexture albedo;
    GraphTexture normal;
    GraphTexture emissive;
    // 한 변의 texel 수다.
    uint32 size = 0;
};

// atlas의 자원이다(시험·진단의 되읽기). 없으면 모두 null이다.
struct RadiaSurfaceHandles {
    RenderHandle depth;
    RenderHandle albedo;
    RenderHandle normal;
    RenderHandle emissive;
};

// 장면마다의 surface cache atlas를 갖고, 캡처한 페이지를 옮긴다(Docs/Design/Renderer 37.5g절 4.2).
// RendererGpu가 하나를 갖는다.
//
// 사용 예(장면 pass 앞):
//   (void)surfaces.Prepare(frame, renderer.Radia(), scene);
//   ... // 카드를 임시 캡처 atlas에 그린다
//   (void)surfaces.RecordUpdate(frame, radiaScene, settings.dilation, targets, scene);
//   RadiaSurfaceBinding binding;
//   if (surfaces.FindBinding(scene, frame.number, binding)) { ... }
//   surfaces.Release(retired);               // 장치를 닫을 때
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API RadiaSurfaceGpu {
public:
    explicit RadiaSurfaceGpu(Allocator& allocator) noexcept : scenes_(allocator) {
    }

    RadiaSurfaceGpu(const RadiaSurfaceGpu&) = delete;
    RadiaSurfaceGpu& operator=(const RadiaSurfaceGpu&) = delete;

    void SetShaders(RadiaSurfaceShaders&& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.IsOpen();
    }

    // 장면의 atlas를 이 그래프에 둔다. 찍은 페이지가 없는 장면은 만들지 않는다. 새로 만들면 "표면
    // 없음"으로 지우고, 있던 것을 잃어서 새로 만들었으면 카드를 모두 다시 찍게 한다. Radia가 꺼져
    // 있으면 자원을 모두 놓는다. 오류: 할당·장치 자원 실패(그 그래프에는 binding이 없다).
    Result<void> Prepare(const SceneGpuFrame& frame, RendererRadia& radia,
                         RenderSceneId scene) noexcept;

    // 이번에 찍은 페이지를 targets에서 atlas로 옮기는 pass를 넣는다. 찍은 페이지가 없으면 아무것도
    // 넣지 않는다. 오류: binding이나 셰이더가 없으면 NotFound, 그 밖은 할당·그래프·파이프라인
    // 오류.
    Result<void> RecordUpdate(const SceneGpuFrame& frame, const RadiaScene& radiaScene,
                              RadiaDilation dilation, const RadiaCaptureTargets& targets,
                              RenderSceneId scene) noexcept;

    // 이 프레임의 Prepare가 준비한 장면이다. 없으면 거짓이다.
    bool FindBinding(RenderSceneId scene, uint64 frameNumber,
                     RadiaSurfaceBinding& out) const noexcept;

    RadiaSurfaceHandles Handles(RenderSceneId scene) const noexcept;

    void RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept;
    void Release(Array<RenderHandle>& retired) noexcept;

private:
    static constexpr uint32 AtlasCount = 4;

    struct SceneEntry {
        RenderSceneId scene;
        // 깊이, 색, 법선, 자체 발광 순서다.
        RenderHandle handles[AtlasCount];
        GraphTexture textures[AtlasCount];
        uint32 size = 0;
        uint64 preparedFrame = NumericLimits<uint64>::Max();

        void Release(Array<RenderHandle>& retired) noexcept;
    };

    SceneEntry* Find(RenderSceneId scene) noexcept;
    const SceneEntry* Find(RenderSceneId scene) const noexcept;
    // 만든 것이 모두 쓸 수 있으면 이 그래프에 두고 참이다.
    Result<bool> ImportAtlases(const SceneGpuFrame& frame, SceneEntry& entry) noexcept;
    Result<void> CreateAtlases(const SceneGpuFrame& frame, uint32 size, SceneEntry& entry) noexcept;

    RadiaSurfaceShaders shaders_;
    Array<SceneEntry> scenes_;
};

} // namespace rocks::render
