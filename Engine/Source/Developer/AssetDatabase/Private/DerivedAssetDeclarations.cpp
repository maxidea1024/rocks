#include <AssetDatabase/DerivedAssetDeclarations.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

// 색인 태그의 레시피 모으기다(Docs/Design/AssetSystem 24.7절).
namespace rocks {

namespace {

constexpr usize DeclarationTagInlineBytes = 128;

// 태그 하나를 읽는다. 레시피가 아닌 글은 오류가 아니라 derived가 null인 선언이다.
Result<void> ReadDeclaration(const AssetIndexEntry& entry, const PackageTag& tag,
                             DerivedAssetDeclarations::Declaration& out) noexcept {
    Allocator& allocator = out.tag.GetAllocator();
    out.declarer = entry.id;
    StringBuilder<DeclarationTagInlineBytes> text(allocator);
    if (auto written = text.TryAppendFormat("{}={}", tag.key.View(), tag.value.View()); !written) {
        return written;
    }

    if (auto assigned = out.tag.TryAssign(text.View()); !assigned) {
        return assigned;
    }

    DerivedAssetRecipe recipe(allocator);
    auto read = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), recipe);
    if (!read) {
        return read.Error() == ErrorCode::CorruptData ? Result<void>::Success()
                                                      : Result<void>::Failure(read.Error());
    }

    auto id = DerivedAssetId(recipe.View());
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    out.derived = id.Value();
    out.recipe = Move(recipe);
    return Result<void>::Success();
}

} // namespace

Result<void> DerivedAssetDeclarations::Refresh(const AssetIndex& index) noexcept {
    if (read_ && revision_ == index.Revision()) {
        return Result<void>::Success();
    }

    Allocator& allocator = rows_.GetAllocator();
    Array<Declaration> rows(allocator);
    for (usize at = 0; at < index.Count(); ++at) {
        const AssetIndexEntry& entry = index.At(at);
        // 같은 id 둘은 어느 쪽도 쿠킹 대상이 아니다(DuplicateAssetId).
        if (entry.duplicateId) {
            continue;
        }

        for (const PackageTag& tag : entry.tags) {
            if (!IsDerivedAssetTagKey(tag.key.View())) {
                continue;
            }

            Declaration row(allocator);
            if (auto read = ReadDeclaration(entry, tag, row); !read) {
                return read;
            }

            if (auto pushed = rows.TryPushBack(Move(row)); !pushed) {
                return pushed;
            }
        }
    }

    rows_ = Move(rows);
    revision_ = index.Revision();
    read_ = true;
    return Result<void>::Success();
}

} // namespace rocks
