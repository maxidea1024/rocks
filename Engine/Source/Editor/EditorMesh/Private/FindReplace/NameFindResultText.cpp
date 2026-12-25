#include "NameFindResultText.h"

#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace name_find_result_text_file {

namespace {

constexpr TextLiteral MorphsText = Loc("NameFind.Result.MorphTargets", "Morph targets: {Names}");
constexpr TextLiteral ParametersText =
    Loc("NameFind.Result.MaterialParameters", "Material parameters: {Names}");
constexpr TextLiteral JoinText = Invariant("{Shown}, {Next}");
constexpr StringView Separator = ", ";

Result<Text> JoinNames(Allocator& allocator, NamePool& names, Span<const Name> list) noexcept {
    StringBuilder text(allocator);
    for (usize index = 0; index < list.Size(); ++index) {
        const auto lease = names.Acquire(list[index]);
        if (!lease) {
            return Result<Text>::Failure(lease.Error());
        }

        auto added = index != 0 ? text.TryAppend(Separator) : Result<void>::Success();
        if (added) {
            added = text.TryAppend(lease.Value().View());
        }

        if (!added) {
            return Result<Text>::Failure(added.Error());
        }
    }

    return Result<Text>::Success(Text::FromValue(text.View()));
}

} // namespace

} // namespace name_find_result_text_file

using namespace name_find_result_text_file;

Result<Text> MakeNameFindResultText(Allocator& allocator, NamePool& names,
                                    const NameFindResult& result) noexcept {
    auto shown = JoinNames(allocator, names, result.names.View());
    if (!shown) {
        return shown;
    }

    Text text = Move(shown.Value());
    const auto append = [&](const TextLiteral& pattern, Span<const Name> list) noexcept {
        if (list.IsEmpty()) {
            return Result<void>::Success();
        }

        const auto joined = JoinNames(allocator, names, list);
        if (!joined) {
            return Result<void>::Failure(joined.Error());
        }

        Text part = pattern.Format({{"Names", joined.Value()}});
        text = text.IsEmpty() ? Move(part) : JoinText.Format({{"Shown", text}, {"Next", part}});
        return Result<void>::Success();
    };
    auto added = append(MorphsText, result.morphs.View());
    if (added) {
        added = append(ParametersText, result.parameters.View());
    }

    return added ? Result<Text>::Success(Move(text)) : Result<Text>::Failure(added.Error());
}

} // namespace rocks::editor
