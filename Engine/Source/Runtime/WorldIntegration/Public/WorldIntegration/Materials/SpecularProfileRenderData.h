#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderData/RenderSpecularProfileDesc.h>

namespace rocks {

class ObjectRegistry;
class SpecularProfile;
struct ObjectAccessContext;

// SpecularProfile 에셋 하나를 렌더러에 보낼 값으로 바꾼 것이다(Docs/Design/LayeredSurface 12.3절).
// MaterialRenderCache가 만들고 장면 연결이 profile 추가·갱신 명령에 복사한다. 렌더 머티리얼이
// Ready가 된 뒤에는 texture만 바뀐다(텍스처의 새 판).
struct SpecularProfileRenderData {
    render::RenderSpecularProfileSample curves[render::RenderSpecularProfileSamples];
    // 곡선 대신 쓰는 텍스처 에셋이다(null이면 없음).
    AssetId textureAsset;
    // 그 렌더 텍스처다. MaterialRenderCache가 텍스처가 정해진 뒤 채운다.
    render::RenderProfileTexture texture;
    bool halfVector = false;

    // 이 값을 빌려 가리키는 기술이다.
    render::RenderSpecularProfileDesc Desc() const noexcept {
        render::RenderSpecularProfileDesc desc;
        desc.curves = Span<const render::RenderSpecularProfileSample>(
            curves, render::RenderSpecularProfileSamples);
        desc.texture = texture;
        desc.halfVector = halfVector;
        return desc;
    }
};

// profile의 커브를 표본으로 바꾸고 찾는 방식과 텍스처 에셋 id를 옮긴다(texture는 비운다). 키도 커브
// 에셋도 없는 곡선은 흰색이다. 오류: 커브 에셋이나 텍스처를 풀지 못함(Resolve의 오류). 에셋
// Registry 접근 범위 안에서 부른다.
//
// 사용 예:
//   auto data = SharedPtr<SpecularProfileRenderData>::TryMake(allocator);
//   if (auto built = BuildSpecularProfileRenderData(registry, access, profile, *data.Value());
//       !built) { … }
ROCKS_WORLDINTEGRATION_API Result<void>
BuildSpecularProfileRenderData(ObjectRegistry& registry, const ObjectAccessContext& access,
                               const SpecularProfile& profile,
                               SpecularProfileRenderData& out) noexcept;

} // namespace rocks
