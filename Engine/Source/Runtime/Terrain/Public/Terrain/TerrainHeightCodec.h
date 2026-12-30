#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// heightmap 법선 texel의 두 byte다(UE heightmap texel의 B·A — 법선 X·Y).
struct TerrainPackedNormal {
    uint8 x = 0;
    uint8 y = 0;

    friend constexpr bool operator==(const TerrainPackedNormal&,
                                     const TerrainPackedNormal&) noexcept = default;
};

// 지형 높이·법선의 저장 부호다(Docs/Design/Terrain 2.1절 6·7 — UE LandscapeDataAccess, 식과 float
// 연산 순서를 그대로 옮긴다). 높이는 16 bit 부호 없는 값 h이고 Actor scale 전 로컬 높이(cm)는
// (h − 32768) / 128이다. Actor scale Z 100이면 범위 ±256 m, 간격 0.78 cm다. 법선은 X·Y만 두 byte에
// 두고 Z는 읽을 때 복원한다.
//
// 사용 예:
//   const uint16 h = TerrainHeightCodec::FromLocalHeight(12.5f);   // 34368
//   const float cm = TerrainHeightCodec::ToLocalHeight(h);         // 12.5
//   const TerrainPackedNormal n = TerrainHeightCodec::PackNormal(Vec3d(0.0, 0.0, 1.0)); // 127·127
struct ROCKS_TERRAIN_API TerrainHeightCodec {
    // 로컬 높이 0의 값이다(UE LandscapeDataAccess::MidValue). 새 지형과 표준 edit layer의 "변화
    // 없음"이 이 값이다.
    static constexpr uint16 DefaultHeight = 32768;
    static constexpr float MidValue = 32768.0f;
    static constexpr float MaxValue = 65535.0f;

    // 값 하나가 로컬 cm로 얼마인지다(UE LANDSCAPE_ZSCALE = 1/128, LANDSCAPE_INV_ZSCALE = 128).
    static constexpr float HeightScale = 1.0f / 128.0f;
    static constexpr float InverseHeightScale = 128.0f;

    // 법선 성분 0의 부호 중심이다(UE MidNormalValue 127.5). 기본 texel의 법선 byte는 이 값을 정수로
    // 자른 127이다(UE GetDefaultPackedHeightColor — static_cast<uint8>(127.5f)).
    static constexpr double NormalMid = 127.5;
    static constexpr uint8 DefaultNormal = 127;

    // 16 bit 값을 로컬 높이(cm, Actor scale 전)로 바꾼다(UE GetLocalHeight).
    static constexpr float ToLocalHeight(uint16 height) noexcept {
        return (static_cast<float>(height) - MidValue) * HeightScale;
    }

    // 로컬 높이(cm)를 16 bit 값으로 바꾼다(UE GetTexHeight: clamp(높이 × 128 + 32768, 0, 65535)를
    // floor(x + 0.5)로 반올림). 범위 밖은 끝 값으로 자른다(무한대 포함). NaN은 계약 위반이며 Debug
    // 빌드에서 assert로 멈춘다.
    static uint16 FromLocalHeight(float localHeight) noexcept;

    // 법선을 두 byte로 부호화한다(UE PackNormal: GetSafeNormal 뒤 clamp(성분 × 127.5 + 127.5, 0,
    // 255)를 정수로 자름). 길이 제곱이 1e-8보다 작으면 0 벡터로 보고 127·127이 된다.
    static TerrainPackedNormal PackNormal(const Vec3d& normal) noexcept;

    // 두 byte에서 단위 법선을 복원한다(UE UnpackNormal: 성분 = 2 × byte / 255 − 1을 float로 구하고,
    // Z = sqrt(max(1 − X² − Y², 0))는 UE FVector처럼 double로 계산한다).
    static Vec3d UnpackNormal(TerrainPackedNormal packed) noexcept;
};

} // namespace rocks
