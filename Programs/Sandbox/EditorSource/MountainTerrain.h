#pragma once

#include "MountainGrid.h"
#include "MountainLayer.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace sandbox::mountain {

// 만들 산맥의 입력이다.
struct MountainTerrainDesc {
    rocks::uint32 seed = 0;
    // 한 변의 길이(m)다. 산의 높이와 골짜기의 간격은 이 길이와 함께 바뀐다.
    float extent = 4032.0f;
    // 격자를 촘촘하게 하는 단계 수다(1–4). 한 변의 정점 수가 127, 253, 505, 1009다.
    rocks::int32 levels = 4;
};

// 산맥의 높이와 칠 layer weight다(Docs/Design/Terrain 14.7.5절 TN5g3). World와 지형 시스템을
// 모르는 값이다. 장면이 CreateTerrain과 TerrainEditData::WriteWeights에 넣는다.
//
// 사용 예:
//   MountainTerrain mountain(allocator);
//   MountainTerrainDesc desc;
//   desc.seed = 7;
//   if (auto built = mountain.Build(desc); !built) { return built; }
//   const float peak = mountain.heights[...];
struct MountainTerrain {
    explicit MountainTerrain(rocks::Allocator& allocator) noexcept
        : heights(allocator),
          weights{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                  rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          allocator_(allocator) {
    }

    // 산맥을 만든다. 같은 실행 파일에서 같은 desc면 결과의 byte가 같다. 한 스레드로 풀고, 네
    // 단계는 최적화 빌드에서 수십 초 안팎이다.
    // 오류: extent가 0 이하이거나 유한하지 않음, levels가 1–4 밖이면 InvalidArgument, 할당 실패는
    // OutOfMemory다. 실패하면 값을 읽지 않는다.
    rocks::Result<void> Build(const MountainTerrainDesc& desc) noexcept;

    // 만든 값이 약속을 어긴 까닭이다(로그에 쓰는 영어 문장). 지켰으면 비어 있다. 보는 것은 셋이다:
    // 높이가 모두 유한하고, 정점마다 weight 넷의 합이 255이고, layer 넷이 모두 어딘가에서 가장
    // 크다.
    rocks::StringView FindFault() const noexcept;

    // 높이와 weight byte의 내용 해시다. 두 결과가 같은지 견주거나 로그에 남긴다.
    rocks::ContentHash HashContents() const noexcept;

    MountainGrid grid;
    // 정점 높이(m)다(행 우선).
    rocks::Array<float> heights;
    // MountainLayer 번호마다 정점 weight다. 네 값의 합은 정점마다 255다.
    rocks::Array<rocks::uint8> weights[MountainLayerCount];

private:
    rocks::Result<void> BuildWeights(rocks::uint32 seed, float extent,
                                     rocks::Span<const float> soil) noexcept;

    rocks::Allocator& allocator_;
};

} // namespace sandbox::mountain
