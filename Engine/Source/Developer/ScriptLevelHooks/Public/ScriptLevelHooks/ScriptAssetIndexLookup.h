#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <ScriptAssets/ScriptAssetLookup.h>

namespace rocks {

class AssetIndex;

// 저작 색인으로 답하는 편집 모드 에셋 조회다(Docs/Design/ScriptRuntime/51-EditAssets.ko.md ea-D4).
// 색인을 빌려 부를 때마다 다시 찾으므로, 새로 만들거나 옮긴 에셋이 다음 링크에 바로 보인다.
//
// 사용 예:
//   ScriptAssetIndexLookup lookup(allocator, assets.Session().Service().Index());
//   ScriptProgramBridges bridges;
//   bridges.editAssets = &lookup;
//
// 수명: index와 allocator는 이 객체보다, 이 객체는 받는 bridge보다 오래 산다. 색인 소유 스레드에서만
// 부른다.
class ROCKS_SCRIPTLEVELHOOKS_API ScriptAssetIndexLookup final : public ScriptAssetLookup {
public:
    ScriptAssetIndexLookup(Allocator& allocator, const AssetIndex& index) noexcept;

    Result<AssetId> FindByPath(StringView path) const noexcept override;
    Result<TypeId> AssetType(AssetId asset) const noexcept override;

private:
    Allocator& allocator_;
    const AssetIndex& index_;
};

} // namespace rocks
