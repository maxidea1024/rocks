#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteRasterArgsGpu.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteBinding;
struct PolyteCullOutput;
struct SceneGpuFrame;

// visibility buffer(R64Uint)다. 배치는 Shared/PolyteVisibilityLayout.h다.
struct PolyteVisibilityTarget {
    GraphTexture texture;
    GraphTextureView write;
    IntVec2 size;
};

// 래스터 한 번의 입력이다. 모두 이 그래프의 것이다.
struct PolyteRasterInputs {
    // view 하나를 고른 결과다. AddPost 뒤에 다시 주면 Post가 더한 cluster만 그린다.
    const PolyteCullOutput* culled = nullptr;
    const PolyteBinding* meshes = nullptr;
    // 섹션 상태 표(R32Uint)다. null이면 모든 섹션이 보이는 단면이다.
    GraphBufferView sections;
    // 장면 깊이(reversed-Z)다. depthOrigin에서 시작하는 사각형이 대상과 겹친다. 시험만 하고 쓰지
    // 않는다.
    GraphTexture depth;
    IntVec2 depthOrigin;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    // 참이면 깊이와 스텐실을 0으로 지우고 시작한다.
    bool clearDepth = false;
};

// 고른 Polyte cluster를 visibility buffer에 그린다(Docs/Design/Polyte 5.5절, UE NaniteCullRaster
// AddPass_Rasterize). 작은 삼각형은 CS가, 큰 삼각형은 간접 그리기가 채운다.
//
// 사용 예(렌더 lane):
//   auto target = raster.CreateTarget(frame, size);
//   inputs.culled = &culled;
//   inputs.clearDepth = true;
//   (void)raster.AddRaster(frame, inputs, target.Value());   // Main
//   ... 현재 HZB를 만들고 culling.AddPost ...
//   inputs.clearDepth = false;
//   (void)raster.AddRaster(frame, inputs, target.Value());   // Post
class ROCKS_RENDERER_API PolyteRasterGpu {
public:
    explicit PolyteRasterGpu(Allocator& allocator) noexcept;
    PolyteRasterGpu(const PolyteRasterGpu&) = delete;
    PolyteRasterGpu& operator=(const PolyteRasterGpu&) = delete;

    // 엔진 셰이더에서 다섯을 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.hardware.map != nullptr;
    }

    // 빈 visibility buffer를 만든다. 오류: size가 0 이하면 InvalidArgument, 그래프·파이프라인 오류.
    Result<PolyteVisibilityTarget> CreateTarget(const SceneGpuFrame& frame, IntVec2 size) noexcept;

    // 이번 단계의 cluster를 target에 그린다. 머티리얼이 깊이를 정하는 섹션은 건너뛴다. culled가
    // 비었으면 clearDepth만 따른다. 돌려주는 버퍼는 이번 단계의 간접 인자이고
    // (PolyteMaterialClusterInputs::rasterArguments), culled가 비었으면 null이다. 오류: 입력이
    // 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<GraphBuffer> AddRaster(const SceneGpuFrame& frame, const PolyteRasterInputs& inputs,
                                  const PolyteVisibilityTarget& target) noexcept;

private:
    struct Shaders {
        PostShaderPass clear;
        PostShaderPass software;
        PostShaderPass hardware;
        uint32 hardwareVertex = NoShaderSetEntry;
        PostShaderPass voxel;
        uint32 voxelVertex = NoShaderSetEntry;
    };

    Allocator* allocator_;
    PolyteRasterArgsGpu arguments_;
    Shaders shaders_;
};

} // namespace rocks::render
