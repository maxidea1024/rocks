#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteBinding;
struct PolyteCullOutput;
struct PolyteVisibilityTarget;
struct SceneGpuFrame;
struct ViewConstants;

// 내보낼 장면 깊이다. origin에서 시작하는 사각형이 visibility buffer와 겹친다.
struct PolyteExportDepth {
    GraphTexture texture;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    IntVec2 origin;
};

struct PolyteVelocityInputs {
    // 그린 cluster를 고른 결과와 그 메시다.
    const PolyteCullOutput* culled = nullptr;
    const PolyteBinding* meshes = nullptr;
    // 섹션 상태 표(R32Uint)다.
    GraphBufferView sections;
    // 현재와 이전의 카메라다.
    const ViewConstants* view = nullptr;
    PolyteExportDepth depth;
    // 이미 그린 장면 velocity다. 이어서 쓴다.
    GraphTexture velocity;
    graphics::PixelFormat velocityFormat = graphics::PixelFormat::Unknown;
};

// visibility buffer를 장면의 깊이와 velocity로 옮긴다(Docs/Design/Polyte 6.1절, UE
// NaniteExportGBuffer.usf EmitSceneDepthPS·EmitVelocityPS). 이미 있는 깊이보다 가까운 픽셀만 쓴다.
//
// 사용 예(렌더 lane):
//   (void)raster.AddRaster(frame, rasterInputs, target);
//   (void)exporter.AddDepth(frame, target, depth);
//   ... velocity pass ...
//   (void)exporter.AddVelocity(frame, target, velocityInputs);
class ROCKS_RENDERER_API PolyteExportGpu {
public:
    explicit PolyteExportGpu(Allocator& allocator) noexcept;
    PolyteExportGpu(const PolyteExportGpu&) = delete;
    PolyteExportGpu& operator=(const PolyteExportGpu&) = delete;

    // 엔진 셰이더에서 둘을 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.velocity.map != nullptr;
    }

    // 깊이를 쓴다. 스텐실은 그대로다. 오류: 입력이 모자라면 InvalidArgument, 할당·그래프·
    // 파이프라인 오류.
    Result<void> AddDepth(const SceneGpuFrame& frame, const PolyteVisibilityTarget& target,
                          const PolyteExportDepth& depth) noexcept;

    // 움직이는 인스턴스의 velocity를 쓴다. 깊이는 읽기만 한다. 오류: AddDepth와 같다.
    Result<void> AddVelocity(const SceneGpuFrame& frame, const PolyteVisibilityTarget& target,
                             const PolyteVelocityInputs& inputs) noexcept;

private:
    struct Shaders {
        PostShaderPass depth;
        PostShaderPass velocity;
    };

    Allocator* allocator_;
    Shaders shaders_;
};

} // namespace rocks::render
