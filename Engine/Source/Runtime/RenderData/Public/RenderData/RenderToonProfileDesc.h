#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>

// toon profile 기술이다(Docs/Design/ToonShading 5절). 게임 lane이 ToonProfile 에셋의 커브를
// 표본으로 바꿔 profile 추가·갱신 명령으로 넘기고, 렌더러가 profile 표 행(atlas slice 번호)을
// 정한다.
//
// 수명: ramp는 packet 동안만 빌린다(렌더러가 적용 때 복사한다). 텍스처는 게임 lane lease가 살린다.
//
// 사용 예(게임 lane):
//   render::RenderToonProfileAdd add;
//   add.id = profileId;
//   add.desc.ramp = samples;            // RenderToonRampSamples개
//   add.desc.settings.shadowExtinction = asset.shadowExtinction;
namespace rocks::render {

// ramp 하나의 표본 수다. 0–1을 512로 나눈 자리라 atlas 폭(64·128·256) 어느 것의 texel 가운데도 표본
// 자리와 겹친다.
inline constexpr uint32 RenderToonRampSamples = 513;

// 네 ramp의 같은 가로 위치 값이다.
struct RenderToonRampSample {
    float diffuse[3] = {};
    // 그림자 투과율 → 빗금 단계다.
    float hatching = 0.0f;
    float specular[3] = {};
    // 반사 밝기 계단의 ramp다.
    float specularIndirect = 0.0f;

    bool operator==(const RenderToonRampSample&) const noexcept = default;
};

// 패턴 텍스처 하나다. 크기와 밉 수는 atlas가 줄여 읽을 밉을 고르는 데 쓴다. 텍스처가 null이거나
// 아직 준비되지 않았으면 그 패턴의 세기를 0으로 본다.
struct RenderToonProfileTexture {
    RenderTextureRef texture;
    uint32 width = 0;
    uint32 height = 0;
    uint32 mips = 0;

    bool operator==(const RenderToonProfileTexture&) const noexcept = default;
};

// ToonProfile 에셋의 숫자 값이다(뜻과 단위는 그 필드와 같다).
struct RenderToonProfileSettings {
    float diffuseOffsetStrength = 0.0f;
    float diffuseOffsetSize = 1.0f;
    float specularOffsetStrength = 0.0f;
    float specularOffsetSize = 1.0f;
    float shadowExtinction = 10.0f;
    float hatchingSize = 1.0f;
    float hatchingStrength = 1.0f;
    float diffuseIndirectScale = 1.0f;
    float specularIndirectScale = 1.0f;
    float specularIndirectRepetition = 0.0f;
    bool diffuseRampIncludesShadow = false;

    bool operator==(const RenderToonProfileSettings&) const noexcept = default;
};

struct RenderToonProfileDesc {
    // 네 ramp의 표본이다(수가 RenderToonRampSamples가 아니면 그 change는 InvalidArgument).
    Span<const RenderToonRampSample> ramp;
    RenderToonProfileSettings settings;
    RenderToonProfileTexture diffuseOffset;
    RenderToonProfileTexture specularOffset;
    RenderToonProfileTexture hatching;
};

struct RenderToonProfileAdd {
    RenderToonProfileId id;
    RenderToonProfileDesc desc;
};

// 값 교체다(행은 그대로).
struct RenderToonProfileUpdate {
    RenderToonProfileId id;
    RenderToonProfileDesc desc;
};

} // namespace rocks::render
