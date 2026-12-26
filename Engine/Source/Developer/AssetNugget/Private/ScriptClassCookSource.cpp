#include <AssetNugget/ScriptClassCookSource.h>

namespace rocks {

Result<bool> ScriptClassCookSourceLink::WriteClassKey(NuggetKeyWriter& writer,
                                                      TypeId type) const noexcept {
    return source_ != nullptr ? source_->WriteClassKey(writer, type) : Result<bool>::Success(false);
}

Result<void> ScriptClassCookSourceLink::AppendClassAssets(TypeId type,
                                                          Array<AssetId>& out) const noexcept {
    return source_ != nullptr ? source_->AppendClassAssets(type, out) : Result<void>::Success();
}

Result<void> WriteScriptClassKeys(NuggetKeyWriter& writer, const ScriptClassCookSource* source,
                                  Span<const TypeId> types, Allocator& allocator) noexcept {
    struct Row {
        TypeId type{};
        ContentHash digest{};
    };

    Array<Row> rows(allocator);
    for (const TypeId& type : types) {
        if (source == nullptr) {
            break;
        }

        NuggetKeyWriter part;
        auto scripted = source->WriteClassKey(part, type);
        if (!scripted) {
            return Result<void>::Failure(scripted.Error());
        }

        if (!scripted.Value()) {
            continue;
        }

        auto digest = part.Finish();
        if (!digest) {
            return Result<void>::Failure(digest.Error());
        }

        if (auto pushed = rows.TryPushBack(Row{type, digest.Value()}); !pushed) {
            return pushed;
        }
    }

    writer.WriteList(rows.Size());
    for (const Row& row : rows) {
        writer.WriteGuid(row.type);
        writer.WriteDigest(row.digest);
    }

    return Result<void>::Success();
}

} // namespace rocks
