#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace sandbox {

// 활공 골짜기의 땅과 심은 것을 담은 파일이다(Docs/Design/SkyCarrierGlide.ko.md "파일").
// Programs/Sandbox/SkyCarrierContent/Sources/Valley/valley_plants.py가 쓴다. 값은
// little-endian이다.

inline constexpr rocks::usize ValleyLayerCount = 3;

// 지형의 높이와 칠 비율이다. 행 우선이고 행마다 size개다.
struct ValleyLand {
    explicit ValleyLand(rocks::Allocator& allocator) noexcept
        : heights(allocator),
          weights{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                  rocks::Array<rocks::uint8>(allocator)} {
    }

    rocks::int32 size = 0;
    // 칸 하나의 크기(m)다.
    float cell = 0.0f;
    // 지형이 저장하는 부호다(TerrainHeightCodec, 세 축의 scale이 칸의 크기).
    rocks::Array<rocks::uint16> heights;
    // 풀, 자갈, 바위의 비율이다. 정점마다 합이 255에 가깝다.
    rocks::Array<rocks::uint8> weights[ValleyLayerCount];
};

// 한 종류를 심은 자리다. 자리는 월드 cm이고 땅의 가운데가 원점이다.
struct ValleyPlants {
    static constexpr rocks::usize NameBytes = 16;

    explicit ValleyPlants(rocks::Allocator& allocator) noexcept : places(allocator) {
    }

    rocks::StringView Name() const noexcept;

    char name[NameBytes + 1] = {};
    rocks::Array<rocks::Transform> places;
};

// path의 땅을 out에 읽는다. 오류: 파일이 없으면 NotFound, 형식이 다르면 CorruptData, 읽기와 할당의
// 오류. 까닭은 Error로 남긴다.
rocks::Result<void> ReadValleyLand(rocks::Allocator& allocator, rocks::StringView path,
                                   ValleyLand& out) noexcept;

// path의 심은 것을 종류마다 out에 읽는다. extent는 땅 한 변의 길이(m)다. 오류는 ReadValleyLand와
// 같다.
rocks::Result<void> ReadValleyPlants(rocks::Allocator& allocator, rocks::StringView path,
                                     double extent, rocks::Array<ValleyPlants>& out) noexcept;

} // namespace sandbox
