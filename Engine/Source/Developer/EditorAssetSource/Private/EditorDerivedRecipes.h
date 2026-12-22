#pragma once

#include <AssetDatabase/DerivedAssetDeclarations.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <AssetRuntime/DerivedAssetRecipes.h>
#include <Core/Containers/Array.h>
#include <EditorAssetSource/EditorAssetSource.h>

namespace rocks {

// 에디터 소스의 저장하지 않은 레시피다(Docs/Design/AssetSystem 23.7절). 레시피마다 사용자 수를
// 세고, 셸 색인의 가상 항목을 디스크 태그와 이 목록에 맞춘다. 소스 소유 스레드에서만 쓴다. 준비
// 스레드는 스냅숏만 보므로 일이 도는 동안에도 셸 색인을 풀 수 있다.
class EditorDerivedRecipes final : public DerivedAssetRecipes {
public:
    explicit EditorDerivedRecipes(EditorAssetSource::Impl& source) noexcept;

    Result<DerivedAssetUse> Acquire(const DerivedAssetRecipeView& recipe) noexcept override;

    // 셸 색인의 가상 항목을 디스크와 목록에 맞춘다. 쓰지 않는 레시피를 먼저 빼고, 색인이 마지막에
    // 푼 때와 다르면 모두 다시 푼다. 색인을 읽는 일(Begin·조회·일 넘기기·기록 거르기) 앞에서
    // 부른다. 준비 통지 안에서는 부르지 않는다(쿠킹이 같은 색인을 읽는 중일 수 있다). 오류: 할당
    // 실패(색인은 그대로이고 다음 호출이 다시 푼다).
    Result<void> Refresh() noexcept;

    // 쥐고 있는 레시피 수와 사용 수의 합이다.
    usize RecipeCount() const noexcept {
        return rows_.Size();
    }

    usize UseCount() const noexcept;

private:
    struct Row {
        explicit Row(Allocator& allocator) noexcept : recipe(allocator) {
        }

        AssetId id{};
        usize users = 0;
        DerivedAssetRecipe recipe;
    };

    void Release(AssetId id) noexcept override;

    // id가 들어갈 자리다(id 순).
    usize PositionOf(AssetId id) const noexcept;
    bool Holds(usize at, AssetId id) const noexcept;

    // 색인의 가상 항목이 마지막에 푼 그대로인가다.
    bool IsCurrent() const noexcept;
    bool HasPrepareHandle(AssetId id) const noexcept;
    // 다른 레시피의 원본인가다. 그 레시피를 만들 때 이것을 연다.
    bool IsSourceOfRow(AssetId id) const noexcept;
    void DropUnused() noexcept;

    EditorAssetSource::Impl& source_;
    DerivedAssetDeclarations declarations_;
    Array<Row> rows_;
    // 마지막에 푼 색인의 두 revision이다.
    uint64 revision_ = 0;
    uint64 derivedRevision_ = 0;
    // 다시 풀어야 하는가다(처음, 앞의 풀기가 실패함).
    bool stale_ = true;
};

} // namespace rocks
