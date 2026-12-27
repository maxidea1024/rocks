#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetDatabase/AssetIndex.h>
#include <Core/Result.h>

// 이 실행에서 쿠킹하는 파생 에셋의 선언 간선이다(Docs/Design/AssetSystem 24.5절 "프로필").
namespace rocks {

// 풀리지 않은 선언(DerivedAssetProblem)과 프로파일이 쿠킹하지 않는 생성기의 선언
// (CookProcessorTable::AddDerivedGenerator의 isCooked)을 거른다. 대상·순서·키·레벨 쿠킹이 모두
// 이것을 써야 한다. 한 곳만 색인을 직접 돌면, 매니페스트에 쓰지 않는 에셋이 남거나 레벨이 쿠킹하지
// 않은 에셋을 가리킨다.
//
// 사용 예:
//   const CookDerivedEdges derived(index, processors, profile);
//   auto walked = derived.ForEach(level, [&](AssetId id) noexcept { return ids.TryPushBack(id); });
//
// 수명: 준 것을 빌린다. 스레드: 색인을 읽는 스레드면 된다.
class CookDerivedEdges {
public:
    // processors나 profile이 null이면 프로파일로 거르지 않는다(처리기 테이블이 없는 호스트와 시험).
    CookDerivedEdges(const AssetIndex& index, const CookProcessorTable* processors,
                     const TargetProfile* profile) noexcept
        : index_(index), processors_(processors), profile_(profile) {
    }

    // 이 프로파일이 생성기 이름 generator의 파생 에셋을 쿠킹하는지다.
    bool CooksGenerator(StringView generator) const noexcept {
        return processors_ == nullptr || profile_ == nullptr ||
               processors_->CooksDerived(generator, *profile_);
    }

    // edge(이 색인의 것)를 따라가는지다.
    bool Follows(const DerivedAssetEdge& edge) const noexcept {
        if (edge.problem != DerivedAssetProblem::None) {
            return false;
        }

        const DerivedAssetRecipe* recipe = index_.FindDerivedRecipe(edge.derived);
        return recipe == nullptr || CooksGenerator(recipe->generator.View());
    }

    // declarer가 선언한 것 가운데 따라가는 파생 에셋의 id를 id 순으로 visit에 준다. 오류: visit의
    // 오류(그때 멈춘다).
    template <class Visit>
    Result<void> ForEach(AssetId declarer, Visit&& visit) const noexcept {
        for (const DerivedAssetEdge& edge : index_.DerivedAssetsOf(declarer)) {
            if (!Follows(edge)) {
                continue;
            }

            if (Result<void> visited = visit(edge.derived); !visited) {
                return visited;
            }
        }

        return Result<void>::Success();
    }

private:
    const AssetIndex& index_;
    const CookProcessorTable* processors_;
    const TargetProfile* profile_;
};

} // namespace rocks
