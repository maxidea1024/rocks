#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderProfileTexture.h>

// specular profile 기술이다(Docs/Design/LayeredSurface 12.3절). 게임 lane이 SpecularProfile 에셋의
// 커브를 표본으로 바꿔 profile 추가·갱신 명령으로 넘기고, 렌더러가 profile 표 행(atlas slice
// 번호)을 정한다.
//
// 수명: curves는 packet 동안만 빌린다(렌더러가 적용 때 복사한다). 텍스처는 게임 lane lease가
// 살린다.
//
// 사용 예(게임 lane):
//   render::RenderSpecularProfileAdd add;
//   add.id = profileId;
//   add.desc.curves = samples;          // RenderSpecularProfileSamples개
namespace rocks::render {

// 곡선 하나의 표본 수다. 0–1을 512로 나눈 자리라 atlas 폭(64·128·256) 어느 것의 texel 가운데도
// 표본 자리와 겹친다.
inline constexpr uint32 RenderSpecularProfileSamples = 513;

// 두 곡선의 같은 가로 위치 값이다. 음수는 렌더러가 0으로 본다.
struct RenderSpecularProfileSample {
    float view[3] = {1.0f, 1.0f, 1.0f};
    float light[3] = {1.0f, 1.0f, 1.0f};

    bool operator==(const RenderSpecularProfileSample&) const noexcept = default;
};

struct RenderSpecularProfileDesc {
    // 두 곡선의 표본이다(수가 RenderSpecularProfileSamples가 아니면 그 change는 InvalidArgument).
    Span<const RenderSpecularProfileSample> curves;
    // 있으면 곡선 대신 쓴다. 아직 준비되지 않았으면 곡선을 쓴다.
    RenderProfileTexture texture;
    // 참이면 (VoH, NoH)로, 아니면 (NoV, NoL)로 찾는다.
    bool halfVector = false;
};

struct RenderSpecularProfileAdd {
    RenderSpecularProfileId id;
    RenderSpecularProfileDesc desc;
};

// 값 교체다(행은 그대로).
struct RenderSpecularProfileUpdate {
    RenderSpecularProfileId id;
    RenderSpecularProfileDesc desc;
};

} // namespace rocks::render
