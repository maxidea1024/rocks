#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RenderToonProfileDesc.h>

namespace rocks {

class ObjectRegistry;
class ToonProfile;
struct ObjectAccessContext;

// ToonProfile 에셋 하나를 렌더러에 보낼 값으로 바꾼 것이다(Docs/Design/ToonShading 5절).
// MaterialRenderCache가 만들고 장면 연결이 profile 추가·갱신 명령에 복사한다. 렌더 머티리얼이
// Ready가 된 뒤에는 patterns만 바뀐다(패턴 텍스처의 새 판 — Docs/Design/RocksStrata 49.4절).
struct ToonProfileRenderData {
    static constexpr uint32 PatternCount = 3;

    render::RenderToonRampSample ramp[render::RenderToonRampSamples];
    render::RenderToonProfileSettings settings;
    // 확산 offset, 반사 offset, 빗금 순의 패턴 텍스처 에셋이다(null이면 없음).
    AssetId patternAssets[PatternCount];
    // 같은 순서의 렌더 텍스처다. MaterialRenderCache가 텍스처가 정해진 뒤 채운다.
    render::RenderToonProfileTexture patterns[PatternCount];

    // 이 값을 빌려 가리키는 기술이다.
    render::RenderToonProfileDesc Desc() const noexcept {
        render::RenderToonProfileDesc desc;
        desc.ramp = Span<const render::RenderToonRampSample>(ramp, render::RenderToonRampSamples);
        desc.settings = settings;
        desc.diffuseOffset = patterns[0];
        desc.specularOffset = patterns[1];
        desc.hatching = patterns[2];
        return desc;
    }
};

// profile의 커브를 표본으로 바꾸고 값과 텍스처 에셋 id를 옮긴다(patterns는 비운다). 키도 커브
// 에셋도 없는 ramp는 UE 기본 ramp다(ToonProfileDefaults.h). 오류: 커브 에셋이나 텍스처를 풀지
// 못함(Resolve의 오류). 에셋 Registry 접근 범위 안에서 부른다.
//
// 사용 예:
//   auto data = SharedPtr<ToonProfileRenderData>::TryMake(allocator);
//   if (auto built = BuildToonProfileRenderData(registry, access, profile, *data.Value()); !built)
//   { … }
ROCKS_WORLDINTEGRATION_API Result<void>
BuildToonProfileRenderData(ObjectRegistry& registry, const ObjectAccessContext& access,
                           const ToonProfile& profile, ToonProfileRenderData& out) noexcept;

} // namespace rocks
