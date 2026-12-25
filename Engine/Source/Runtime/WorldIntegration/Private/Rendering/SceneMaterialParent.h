#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialDesc.h>

namespace rocks {

// 렌더러에 보낸 동적 머티리얼의 값 가운데 부모에서 온 것의 사본이다(Docs/Design/UiToolkit 53.11.7절
// UH6e1 10항). 부모의 새 판이 보이면 옛 판의 desc는 읽을 수 없으므로, 새 판을 기다리는 동안 보낼
// 갱신을 이것으로 채운다. 파라미터와 텍스처는 SceneMaterialRecord가 따로 가진다.
//
// 사용 예:
//   auto kept = parent.Assign(sentDesc);   // 보낼 때
//   parent.Fill(desc);                     // 갱신을 만들 때(desc는 parent를 빌린다)
class SceneMaterialParent {
public:
    explicit SceneMaterialParent(Allocator& allocator) noexcept;

    // desc의 값을 복사한다. 오류: 할당 실패(내용은 쓸 수 없다 — 다시 Assign한다).
    Result<void> Assign(const render::RenderMaterialDesc& desc) noexcept;
    // 복사해 둔 값을 desc에 넣는다. 배열과 후처리 속성은 이 객체의 것을 빌려준다.
    void Fill(render::RenderMaterialDesc& desc) const noexcept;

private:
    Array<render::RenderSubsurfaceProfileId> subsurfaceProfiles_;
    Array<render::RenderToonProfileId> toonProfiles_;
    Array<render::RenderSparseVolumeTextureId> sparseVolumeTextures_;
    Array<render::RenderUserSceneTextureOverride> userSceneTextures_;
    render::RenderSubsurfaceProfileId subsurfaceProfileOverride_;
    render::RenderToonProfileId toonProfileOverride_;
    material::MaterialPostProcessTraits postProcess_;
    Name sceneColorTextureName_;
    float maxWorldPositionOffset_ = 0.0f;
    bool hasPostProcess_ = false;
};

} // namespace rocks
