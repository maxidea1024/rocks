#pragma once

#include "BakeAssetStamps.h"
#include "BentMeshBuild.h"
#include "CapturedSky.h"
#include "ExtractMadeCounts.h"
#include "KeptItems.h"
#include "MaterialBuild.h"
#include "MaterialTextureCheck.h"
#include "MaterialTranslationRecord.h"
#include "MeshBuild.h"
#include "SolvedTexture.h"

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// 추출이 만든 것을 다음 추출이 다시 쓰게 간직한다(Docs/Design/Ignis 14.20.9절 "보관"). 굽는 동안
// 장면을 고치면 추출을 다시 하는데, 대개 에셋은 그대로라 메시 빌드와 머티리얼 번역을 되풀이하지
// 않아도 된다. 간직한 것을 써도 추출의 결과는 같다.
//
// 추출 하나가 끝나야 다음 추출에 넘긴다. profile과 formats가 다른 추출에는 새것을 쓴다.
//
// 예:
//   BakeExtractCache cache;
//   options.cache = &cache;
//   ExtractBakeScene(world, options, first);
//   // 물체를 옮긴 뒤
//   ExtractBakeScene(world, options, second);   // 메시를 다시 짓지 않는다
class ROCKS_IGNIS_API BakeExtractCache {
public:
    // 간직하는 메시 정점의 상한이다. 넘으면 큰 메시부터 버린다. 다시 만들기가 훨씬 비싼 조립 메시는
    // 다른 것이 남지 않았을 때 버린다.
    static constexpr uint64 MaxMeshBytes = 1ull << 30;

    BakeExtractCache() noexcept;
    ~BakeExtractCache();
    BakeExtractCache(const BakeExtractCache&) = delete;
    BakeExtractCache& operator=(const BakeExtractCache&) = delete;

    // 새 추출을 시작한다. 달라진 에셋에 기댄 것을 버린다. 게임 스레드에서 부른다. 오류: 할당 실패.
    Result<void> Begin(const EditorPackageSet& packages) noexcept;

    // 메시가 maxBytes를 넘으면 큰 것부터(조립 메시는 마지막에) 버리고, 쓰는 조합이 없는 번역을
    // 버린다.
    void Trim(uint64 maxBytes) noexcept;

    // 메시 에셋마다다.
    bake_extract::KeptItems<AssetId, bake_extract::MeshBuild> meshes;
    // (메시 에셋, 휜 모양의 키)마다다(BentMeshKey).
    bake_extract::KeptItems<ContentHash, bake_extract::BentMeshBuild> bentMeshes;
    // (에셋, 쓰임, 하늘이면 다시 표본 인자)마다다.
    bake_extract::KeptItems<ContentHash, bake_extract::SolvedTexture> textures;
    // (머티리얼, 용도, 하늘의 Mobility)마다다(MaterialBuildKey).
    bake_extract::KeptItems<ContentHash, bake_extract::MaterialBuild> materials;
    // (용도, 하늘의 Mobility, variantHash)마다다(TranslationKey).
    bake_extract::KeptItems<ContentHash, UniquePtr<bake_extract::MaterialTranslationRecord>>
        translations;
    bake_extract::KeptItems<AssetId, bake_extract::MaterialTextureCheck> materialTextures;
    Optional<bake_extract::CapturedSky> sky;

    bake_extract::BakeAssetStamps stamps;
    bake_extract::ExtractMadeCounts made;
};

} // namespace rocks
