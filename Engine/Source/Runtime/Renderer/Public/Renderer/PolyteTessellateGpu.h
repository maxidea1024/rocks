#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/ShaderSet.h>
#include <RenderData/RenderMaterialDesc.h>
#include <RenderGraph/GraphTypes.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolyteMaterialClusterGpu.h>
#include <Renderer/PolyteSettings.h>
#include <Renderer/PostShaderPass.h>

namespace rocks::render {

struct PolyteVirtualShadowInputs;

// 변위 머티리얼 하나가 쓰는 칸(메인 view는 셰이딩 bin 번호)이다.
struct PolyteDisplacedColumn {
    uint32 column = 0;
    RenderMaterialDisplacement displacement;
};

struct PolyteTessellateInputs {
    // 고른 cluster, 줄의 배치(columns, viewCount, binLimit, binRemap), 이번 단계의 간접 인자다.
    // 목록을 나눈 입력과 같다.
    PolyteMaterialClusterInputs clusters;
    // culling에 준 view들이다(clusters.columns가 0이면 하나).
    Span<const PolyteCullView> views;
    // 비었으면 나눌 것이 없다.
    Span<const PolyteDisplacedColumn> columns;
    // 약해지는 변위가 0이 아니라 가장 안쪽으로 간다(9.2절).
    bool isShadow = false;
    // 변 하나의 토막 수에 곱하는 값이다(PolyteDicingQuality::Scale). 목록이 넘치면 1보다 작다.
    float dicingQuality = 1.0f;
    // 가상 그림자에 그릴 목록이면 culling에 준 것이다. PolytePatchSplitGpu만 본다.
    const PolyteVirtualShadowInputs* virtualShadows = nullptr;
};

// 변위 표면의 삼각형을 화면 크기에 맞게 나눠 줄마다의 작은 삼각형 목록을 만든다(Docs/Design/Polyte
// 9.3–9.4절, UE NaniteSplit와 NaniteDice). 목록을 만드는 이번 단계의 cluster마다 한 번 부른다.
//
// 사용 예:
//   auto pieces = tessellation.AddTessellation(frame, settings, inputs);
//   ... 변위 bin마다 commands.DrawIndirect(arguments, PolyteShadingGpu::ArgumentOffset(row)) ...
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API PolyteTessellateGpu {
public:
    explicit PolyteTessellateGpu(Allocator& allocator) noexcept;
    PolyteTessellateGpu(const PolyteTessellateGpu&) = delete;
    PolyteTessellateGpu& operator=(const PolyteTessellateGpu&) = delete;

    // 엔진 셰이더에서 CS 여덟을 연다. 오류: 집합에 없으면 NotFound, 할당 실패.
    Result<void> Open(ShaderSet& shaders) noexcept;

    bool IsOpen() const noexcept {
        return shaders_.list.map != nullptr;
    }

    // 장치의 버퍼에 드는 만큼으로 낮춘 상한을 넣은 설정이다. 카운터를 읽을
    // 때(PolyteCullGpu::Collect) 준다. 그러지 않으면 장치가 줄인 목록이 넘친 것을 모른다.
    PolyteSettings FittingSettings(const PolyteSettings& settings) const noexcept;

    // 고른 cluster나 변위 칸이 없으면 빈 결과다. 목록이 넘치면 뒤의 patch가 빠지고, 필요한 수가
    // culling의 카운터에 남는다. 오류: 입력이 모자라거나 줄이 2^20개를 넘으면 InvalidArgument,
    // 장치의 버퍼에 가장 작은 목록도 들지 않으면 CapacityExceeded, 할당·그래프·파이프라인 오류.
    Result<PolyteTessellationOutput> AddTessellation(const SceneGpuFrame& frame,
                                                     const PolyteSettings& settings,
                                                     const PolyteTessellateInputs& inputs) noexcept;

    // pieces가 나눈 patch를 hzb에 견주어 가려진 몫과 픽셀을 덮지 않는 몫을 culling의 카운터에
    // 더한다. hzb는 pieces를 나눈 view의 이번 프레임 피라미드다. PolyteSettings::dicingStatistics로
    // 나눈 것이 아니면 아무것도 하지 않는다. 그리는 목록은 바꾸지 않는다.
    Result<void> AddStatistics(const SceneGpuFrame& frame, const PolyteTessellationOutput& pieces,
                               GraphTextureView hzb) const noexcept;

private:
    struct Shaders {
        PostShaderPass clusters;
        PostShaderPass arguments;
        PostShaderPass triangles;
        PostShaderPass split;
        PostShaderPass refitRows;
        PostShaderPass rows;
        PostShaderPass list;
        PostShaderPass statistics;
    };

    Allocator* allocator_;
    Shaders shaders_;
    // 설정의 두 상한이 wantedLimits_일 때 장치의 버퍼에 드는 상한이다.
    uint32 wantedLimits_[2] = {};
    uint32 fittingLimits_[2] = {};
    bool clampReported_ = false;
};

// 나눈 결과가 드는 버퍼의 배치다. 단위는 word다.
struct PolyteTessellationPlaces {
    uint32 clusters = 0;
    uint32 pending = 0;
    uint32 patches = 0;
    uint32 microTriangles = 0;
    uint32 end = 0;
    // 두 patch 목록 각각과 작은 삼각형 목록의 용량이다.
    uint32 patchCapacity = 0;
    uint32 microCapacity = 0;

    bool operator==(const PolyteTessellationPlaces&) const noexcept = default;
};

// 버퍼가 limitWords를 넘으면 들 때까지 patch와 작은 삼각형의 용량을 절반씩 줄인다. 오류: 하나씩만
// 두어도 넘으면 CapacityExceeded.
//
// 사용 예: auto places = PlacePolyteTessellation(rows, clusters, patches, triangles, limit);
ROCKS_RENDERER_API Result<PolyteTessellationPlaces>
PlacePolyteTessellation(uint32 rowCount, uint32 clusterCapacity, uint32 patchCapacity,
                        uint32 microCapacity, uint64 limitWords) noexcept;

} // namespace rocks::render
