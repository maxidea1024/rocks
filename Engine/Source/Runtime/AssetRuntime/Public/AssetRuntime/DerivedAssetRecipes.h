#pragma once

#include <AssetRuntime/DerivedAssetRecipeView.h>
#include <AssetRuntime/DerivedAssetUse.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

// 아직 저장하지 않은 파생 에셋 레시피를 에셋 요청에서 쓰게 하는 창구다(Docs/Design/AssetSystem
// 23.7절). 에디터에서 지형의 레이어 조합을 고치면 저장하기 전에도 그 조합의 머티리얼이 필요하다.
// AssetManager::DerivedRecipes가 주며, 쿠킹한 게임에서는 null이다(조합이 이미 매니페스트에 있다).
//
// 사용 예:
//   if (DerivedAssetRecipes* recipes = manager.DerivedRecipes()) {
//       auto use = recipes->Acquire({"TerrainMaterial", material, "0:grass,1:rock"});
//       if (!use) { return use.Error(); }
//       auto ticket = manager.RequestAsset({use.Value().Id()});
//       uses.TryPushBack(Move(use.Value()));   // 쓰는 동안 쥔다
//   }
//
// 스레드: AssetManager의 소유 스레드에서만 부른다.
class DerivedAssetRecipes {
public:
    // 레시피를 쓰기 시작한다. 돌아온 뒤 바로 그 id를 요청할 수 있다. 같은 레시피를 여럿이 쓰면 수를
    // 세므로 하나가 놓아도 남는다. 레시피의 원본이 또 다른 저장하지 않은 파생 에셋이면 그 사용도
    // 함께 쥔다. 오류: 다른 스레드 WrongThread, 준비 통지 안 WrongContext, 레시피 규칙 위반이나
    // 생성기의 값 거부 InvalidArgument, 등록되지 않은 생성기 NotFound, 디스크의 에셋과 같은 id
    // AlreadyExists, 할당 실패.
    virtual Result<DerivedAssetUse> Acquire(const DerivedAssetRecipeView& recipe) noexcept = 0;

protected:
    ~DerivedAssetRecipes() = default;

    // 구현이 Acquire의 결과를 만든다. 만든 값마다 Release가 한 번 불린다.
    static DerivedAssetUse MakeUse(DerivedAssetRecipes& owner, AssetId id) noexcept {
        return DerivedAssetUse(owner, id);
    }

private:
    friend class DerivedAssetUse;

    // 사용 하나를 놓는다. 모르는 id와 다른 스레드는 platform::Fatal이다.
    virtual void Release(AssetId id) noexcept = 0;
};

} // namespace rocks
