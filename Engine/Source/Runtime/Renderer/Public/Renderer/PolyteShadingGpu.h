#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteShadingBinTable.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteBinding;
struct PolyteExportDepth;
struct PolyteViewOutput;
struct SceneGpuFrame;

// 머티리얼 깊이의 형식이다. 값은 bin 번호 / 65536이다.
inline constexpr graphics::PixelFormat PolyteMaterialDepthFormat = graphics::PixelFormat::D32Float;

struct PolyteShadingInputs {
    // 그린 cluster와 visibility buffer, 그 메시다. 모두 이 그래프의 것이다.
    const PolyteViewOutput* drawn = nullptr;
    const PolyteBinding* meshes = nullptr;
    // 섹션 상태 표(R32Uint)다.
    GraphBufferView sections;
    // 보통 메시까지 그린 장면 깊이와, 그 텍스처의 크기다.
    const PolyteExportDepth* depth = nullptr;
    IntVec2 bufferSize;
    // view가 셰이딩할 bin이다(번호 오름차순 — PolyteViewRows::bins).
    Span<const PolyteShadingBin> bins;
};

// bin마다 간접 그리기 하나를 할 자료다. 만든 그래프에서만 쓴다.
struct PolyteShadingOutput {
    // 장면 버퍼와 크기가 같다. 셰이딩하지 않는 픽셀은 0이다.
    GraphTexture materialDepth;
    // Shared/PolyteShadingLayout.h의 raw 버퍼들이다. arguments에서 bin의 자리는 ArgumentOffset이다.
    GraphBuffer state;
    GraphBuffer tiles;
    GraphBuffer arguments;

    bool IsEmpty() const noexcept {
        return materialDepth.IsNull();
    }
};

// view의 Polyte 픽셀을 셰이딩 bin과 8 × 8 타일로 나눈다(Docs/Design/Polyte 6.2.2절, UE
// NaniteShading ShadeBinning). 보통 base pass 뒤에 부른다.
//
// 사용 예(렌더 lane):
//   auto tiles = shading.AddTiles(frame, inputs);
//   for (const PolyteShadingBin& bin : inputs.bins) {
//       commands.DrawIndirect(arguments, PolyteShadingGpu::ArgumentOffset(bin.number));
//   }
class ROCKS_RENDERER_API PolyteShadingGpu {
public:
    explicit PolyteShadingGpu(Allocator& allocator) noexcept;
    PolyteShadingGpu(const PolyteShadingGpu&) = delete;
    PolyteShadingGpu& operator=(const PolyteShadingGpu&) = delete;

    // 엔진 셰이더에서 다섯을 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.list.map != nullptr;
    }

    // 머티리얼 깊이와 타일 목록을 만들고, decal을 받는 bin의 픽셀에 장면 스텐실의
    // RendererStencilReceiveDecal을 세운다. 그린 것이나 bin이 없으면 빈 결과다. 오류: 입력이
    // 모자라면 InvalidArgument, 할당·그래프·파이프라인 오류.
    Result<PolyteShadingOutput> AddTiles(const SceneGpuFrame& frame,
                                         const PolyteShadingInputs& inputs) const noexcept;

    // arguments 안에서 bin의 DrawIndirectArguments가 있는 byte 자리다.
    static uint64 ArgumentOffset(uint32 bin) noexcept;

private:
    struct Shaders {
        PostShaderPass materialDepth;
        PostShaderPass stencil;
        PostShaderPass count;
        PostShaderPass arguments;
        PostShaderPass list;
    };

    Allocator* allocator_;
    Shaders shaders_;
};

} // namespace rocks::render
