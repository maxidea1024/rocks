#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <WorldIntegration/Components/SplineMeshParams.h>

namespace sandbox {

// 활공 골짜기의 땅, 길, 심은 것을 담은 파일이다(Docs/Design/SkyCarrierGlideJourney.ko.md "심기").
// 땅과 길은 Programs/Sandbox/SkyCarrierContent/Sources/Valley의 valley_roads.py가, 심은 것은
// valley_plants.py가 쓴다. 값은 little-endian이다.

// 풀, 자갈, 바위, 길이다. valley.land에는 앞의 셋만 있고, 길은 지형 스플라인이 칠한다.
inline constexpr rocks::usize ValleyLayerCount = 4;
inline constexpr rocks::usize ValleyPaintedCount = 3;

// 지형의 높이와 칠 비율이다. 행 우선이고 행마다 size개다.
struct ValleyLand {
    explicit ValleyLand(rocks::Allocator& allocator) noexcept
        : heights(allocator),
          weights{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                  rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    rocks::int32 size = 0;
    // 칸 하나의 크기(m)다.
    float cell = 0.0f;
    // 지형이 저장하는 부호다(TerrainHeightCodec, 세 축의 scale이 칸의 크기).
    rocks::Array<rocks::uint16> heights;
    // 층의 비율이다. ReadValleyLand로 읽으면 앞의 셋이 정점마다 합 255이고 길은 비어 있다.
    rocks::Array<rocks::uint8> weights[ValleyLayerCount];
};

// 길의 구간이 만드는 것이다.
enum class ValleyRoadKind : rocks::uint32 {
    // 땅을 깎고 칠하기만 한다.
    Shape,
    // 땅을 깎고 칠하고, 길의 메시도 놓는다.
    Road,
    // 울타리만 놓는다. 땅은 그대로다.
    Fence
};

// 길의 조절점이다. 자리는 월드 cm이고 땅의 가운데가 원점이다.
struct ValleyRoadPoint {
    // 옆 비탈의 가장 넓은 폭(cm)이다.
    static constexpr float WidestSide = 2400.0f;

    rocks::Vec3d location;
    rocks::Rotator<double> rotation;
    // 평평한 자리에서 원래 땅까지 이어지는 옆 비탈의 폭(cm)이다. 가파른 산허리일수록 넓다.
    float leftSide = 0.0f;
    float rightSide = 0.0f;
};

// 두 조절점을 잇는 구간이다.
struct ValleyRoadSegment {
    rocks::uint32 start = 0;
    rocks::uint32 end = 0;
    ValleyRoadKind kind = ValleyRoadKind::Shape;
};

// 골짜기의 길이다. 구간의 차례가 곧 땅에 겹치는 차례다(뒤가 앞을 덮는다).
struct ValleyRoads {
    explicit ValleyRoads(rocks::Allocator& allocator) noexcept
        : points(allocator), segments(allocator) {
    }

    rocks::Array<ValleyRoadPoint> points;
    rocks::Array<ValleyRoadSegment> segments;
};

// 길을 따라 놓는 메시의 종류다. 값이 그대로 valley.strips에 적힌다.
enum class ValleyStripMesh : rocks::uint32 {
    // 바큇자국과 자갈이 있는 길의 띠다.
    Track,
    // 길섶의 나무 울타리다. 두 조각은 어느 차례로 이어도 맞물린다.
    FenceA,
    FenceB
};

inline constexpr rocks::usize ValleyStripMeshCount = 3;

// 길을 따라 놓인 메시 하나다. 곡선은 place의 local cm이다.
struct ValleyRoadStrip {
    ValleyStripMesh mesh = ValleyStripMesh::Track;
    rocks::Transform place = rocks::Transform::Identity();
    rocks::SplineMeshParams curve;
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

// 땅에 얹는 데칼 하나다(자국, 웅덩이, 돌, 낙엽, 풀, 맨땅, 바위의 얼룩).
struct ValleyDecal {
    // 자리는 월드 cm이고 땅의 가운데가 원점이다. 회전의 지역 X축이 땅을 본다.
    rocks::Transform place = rocks::Transform::Identity();
    // 상자의 반 크기(cm)다: 깊이, 폭, 길이.
    rocks::Vec3d size;
    // rgb는 그림에 곱하는 색, a는 진하기다.
    rocks::LinearColor tint;
};

// 한 종류의 데칼이다. 재질은 MI_Decal<이름>이다.
struct ValleyDecals {
    explicit ValleyDecals(rocks::Allocator& allocator) noexcept : places(allocator) {
    }

    rocks::StringView Name() const noexcept;

    char name[ValleyPlants::NameBytes + 1] = {};
    rocks::Array<ValleyDecal> places;
};

// path의 땅을 out에 읽는다. 오류: 파일이 없으면 NotFound, 형식이 다르면 CorruptData, 읽기와 할당의
// 오류. 까닭은 Error로 남긴다.
rocks::Result<void> ReadValleyLand(rocks::Allocator& allocator, rocks::StringView path,
                                   ValleyLand& out) noexcept;

// WriteValleyGround가 쓴 path의 땅을 네 층 모두 out에 읽는다. hash는 파일의 해시다. 오류는
// ReadValleyLand와 같다.
rocks::Result<void> ReadValleyGround(rocks::Allocator& allocator, rocks::StringView path,
                                     ValleyLand& out, rocks::ContentHash& hash) noexcept;

// path의 길을 out에 읽는다. extent는 땅 한 변의 길이(m)다. 오류는 ReadValleyLand와 같고, 없는
// 조절점을 잇는 구간도 CorruptData다.
rocks::Result<void> ReadValleyRoads(rocks::Allocator& allocator, rocks::StringView path,
                                    double extent, ValleyRoads& out) noexcept;

// 길까지 만든 땅을 directory의 fileName에 쓴다. 심을 자리를 정하는 도구가 읽는다. hash는 쓴 파일의
// 해시다. 오류: 파일 쓰기와 할당의 오류. 까닭은 Error로 남긴다.
rocks::Result<void> WriteValleyGround(rocks::Allocator& allocator, rocks::StringView directory,
                                      rocks::StringView fileName, const ValleyLand& land,
                                      rocks::ContentHash& hash) noexcept;

// 길에 놓인 메시를 directory의 fileName에 쓴다. 스플라인이 없는 게임 World가 읽는다. ground는
// WriteValleyGround가 준 해시다. 오류: 파일 쓰기와 할당의 오류. 까닭은 Error로 남긴다.
rocks::Result<void> WriteValleyStrips(rocks::Allocator& allocator, rocks::StringView directory,
                                      rocks::StringView fileName, const rocks::ContentHash& ground,
                                      const rocks::Array<ValleyRoadStrip>& strips) noexcept;

// WriteValleyStrips가 쓴 path를 out에 읽는다. 오류는 ReadValleyPlants와 같다: 다른 땅의 파일이면
// 레벨을 다시 저장해야 한다.
rocks::Result<void> ReadValleyStrips(rocks::Allocator& allocator, rocks::StringView path,
                                     const rocks::ContentHash& ground,
                                     rocks::Array<ValleyRoadStrip>& out) noexcept;

// path의 심은 것을 종류마다 out에 읽는다. extent는 땅 한 변의 길이(m)이고, ground는
// WriteValleyGround가 준 해시다. 오류는 ReadValleyLand와 같고, 다른 땅에 맞춰 심은 파일이면
// InvalidState다: valley_plants.py를 다시 돌려야 한다.
rocks::Result<void> ReadValleyPlants(rocks::Allocator& allocator, rocks::StringView path,
                                     double extent, const rocks::ContentHash& ground,
                                     rocks::Array<ValleyPlants>& out) noexcept;

// path의 데칼을 종류마다 out에 읽는다. 오류는 ReadValleyPlants와 같다: 다른 땅에 맞춘 파일이면
// valley_decals.py를 다시 돌려야 한다.
rocks::Result<void> ReadValleyDecals(rocks::Allocator& allocator, rocks::StringView path,
                                     double extent, const rocks::ContentHash& ground,
                                     rocks::Array<ValleyDecals>& out) noexcept;

} // namespace sandbox
