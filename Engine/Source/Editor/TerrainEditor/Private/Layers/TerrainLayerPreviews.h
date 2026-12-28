#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetRuntime/DerivedAssetUse.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class DerivedAssetRecipes;

// 칠 layer 썸네일이 그릴 파생 머티리얼들이다(Docs/Design/Terrain 8.10.5절 TND41). 얻은 쪽이 쥐는
// 동안 색인에 남는다. 줄은 편집 모드보다 오래 살 수 있으므로, 모드가 끝날 때 Clear가 남은 것을
// 모두 놓는다.
//
// 사용 예:
//   auto use = previews.Acquire(recipes, material, "Grass");
//   if (use) { content.asset = use.Value()->Id(); }   // 줄이 use를 쥔다
//   ...
//   previews.Clear();   // 쥐고 있던 use의 IsValid가 거짓이 된다
//
// UI 스레드 전용이다.
class TerrainLayerPreviews final {
public:
    TerrainLayerPreviews() noexcept = default;
    ~TerrainLayerPreviews() {
        Clear();
    }

    TerrainLayerPreviews(const TerrainLayerPreviews&) = delete;
    TerrainLayerPreviews& operator=(const TerrainLayerPreviews&) = delete;

    // material에서 layer만 칠한 머티리얼이다. recipes는 Clear까지 산다. 오류: 할당 실패,
    // EncodeTerrainLayerPreview와 DerivedAssetRecipes::Acquire의 오류.
    Result<SharedPtr<DerivedAssetUse>> Acquire(DerivedAssetRecipes& recipes,
                                               const AssetId& material, StringView layer) noexcept;
    void Clear() noexcept;

private:
    // 얻은 쪽이 놓은 것은 다음 Acquire가 뺀다.
    Array<WeakPtr<DerivedAssetUse>> uses_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
