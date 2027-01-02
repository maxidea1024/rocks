#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderMeshPolyte.h>
#include <Renderer/MemoryRenderStreamSource.h>

#if SANDBOX_POLYTE_BUILD
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteEncode.h>

#include "PolyteTestShape.h"

namespace sandbox {

class PolyteTestAssembly;

// coarse의 섹션 0을 쿠킹처럼 높이 그림으로 나누고 민다(Docs/Design/Polyte 9.8.3절). 높이는
// PolyteTestShape::DisplacementHeight를 texel로 뜬 것이라 PolyteTestShape::MakeDisplaced와 같은
// 모양이고 나누는 방법만 다르다. 거짓이면 나누기나 할당이 실패했다.
bool BakePolyteDisplacement(const PolyteTestShape& coarse, PolyteTestShape& out) noexcept;

// 그 자리에서 Polyte로 빌드한 메시다. 따로 주지 않으면 반지름 100 cm 구다.
//
// 사용 예:
//   PolyteTestMesh mesh(allocator);
//   ok = mesh.Build(96, 192) && polyte.TrackMesh(0, mesh.Desc()).IsOk();
class PolyteTestMesh {
public:
    explicit PolyteTestMesh(rocks::Allocator& allocator) noexcept
        : allocator_(&allocator), dag_(allocator), encoded_(allocator), tables_(allocator),
          pageBytes_(allocator), rootPages_(allocator), uvDensities_(allocator),
          source_(allocator) {
    }

    // 위도 rings칸, 경도 slices칸이고 섹션은 하나, 정점 값은 자리와 법선뿐이다.
    bool Build(rocks::uint32 rings, rocks::uint32 slices) noexcept;

    // shape의 정점 값과 섹션을 모두 담는다(본이 있으면 영향도). explicitTangents가 거짓이면
    // tangent는 담지 않는다.
    bool Build(const PolyteTestShape& shape, bool explicitTangents) noexcept;

    // 위와 같고, 거친 단계를 voxel로 만든다(Docs/Design/Polyte 10장). tangent는 담지 않는다. voxel
    // cluster가 하나도 없으면 거짓이다.
    bool BuildVoxels(const PolyteTestShape& shape,
                     const rocks::PolyteVoxelSettings& voxels) noexcept;

    // 부품을 놓은 조립 메시다(Docs/Design/Polyte 11장). voxels를 켰는데 voxel cluster가 없으면
    // 거짓이다.
    bool BuildAssembly(const PolyteTestAssembly& assembly, bool explicitTangents,
                       const rocks::PolyteVoxelSettings& voxels) noexcept;

    // 준 메시를 빌드한다. 섹션 번호는 sectionCount보다 작다.
    bool Build(const rocks::PolyteDagInput& input, rocks::uint32 sectionCount,
               const rocks::PolyteEncodeSettings& settings) noexcept;

    // 빌드한 cluster 계층이다. 그린 결과를 같은 자료로 CPU에서 확인할 때 쓴다. 조립 메시의 것은
    // 비어 있다.
    const rocks::PolyteDag& Dag() const noexcept {
        return dag_;
    }

    // 이 메시가 사는 동안만 쓴다.
    rocks::render::RenderMeshPolyteDesc Desc() noexcept;

    rocks::uint32 PageCount() const noexcept {
        return static_cast<rocks::uint32>(encoded_.pages.Size());
    }

    // 루트 page를 뺀 수다.
    rocks::uint32 StreamedPageCount() const noexcept {
        return PageCount() - encoded_.rootPageCount;
    }

    // 렌더러가 소스를 놓았는가다.
    bool IsReleased() const noexcept {
        return source_.IsReleased();
    }

private:
    bool Build(const PolyteTestShape& shape, bool explicitTangents,
               const rocks::PolyteVoxelSettings& voxels) noexcept;
    bool Encode(const rocks::PolyteDag& dag, rocks::uint32 sectionCount,
                const rocks::PolyteEncodeSettings& settings) noexcept;

    rocks::Allocator* allocator_;
    rocks::PolyteDag dag_;
    rocks::PolyteEncodedMesh encoded_;
    rocks::Array<rocks::uint32> tables_;
    rocks::Array<rocks::uint32> pageBytes_;
    rocks::Array<rocks::uint8> rootPages_;
    rocks::Array<float> uvDensities_;
    rocks::render::MemoryRenderStreamSource source_;
    rocks::uint32 sectionCount_ = 1;
};

} // namespace sandbox
#endif
