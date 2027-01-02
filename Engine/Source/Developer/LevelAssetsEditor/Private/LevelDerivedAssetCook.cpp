#include "LevelDerivedAssetCook.h"

#include <AssetCooker/CookDerivedEdges.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Object/SoftObjectRef.h>

#include "LevelCookParts.h"

namespace rocks::level_detail {

namespace level_derived_asset_cook {

constexpr LogCategory LogLevelDerivedAssets{"LevelAssets"};

bool IdLess(const AssetId& left, const AssetId& right) noexcept {
    return left.value.high != right.value.high ? left.value.high < right.value.high
                                               : left.value.low < right.value.low;
}

void SortUnique(Array<AssetId>& ids) noexcept {
    algo::Sort(ids.View(), &IdLess);
    usize kept = 0;
    for (usize index = 0; index < ids.Size(); ++index) {
        if (kept == 0 || ids[kept - 1] != ids[index]) {
            ids[kept++] = ids[index];
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)ids.TryResize(kept);
}

bool Contains(Span<const AssetId> sorted, const AssetId& id) noexcept {
    const usize at = algo::LowerBound(sorted, id, &IdLess);
    return at < sorted.Size() && sorted[at] == id;
}

// 이 쿠킹이 따라가는 파생 에셋 선언이다.
CookDerivedEdges DeclaredEdges(const CookContext& context) noexcept {
    return CookDerivedEdges(*context.index, context.processors, context.profile);
}

// 레벨과 구운 안쪽 레벨이 저장 태그로 선언한 파생 에셋이다(id 순·중복 없음). skipped는 세지 않는다.
Result<void> CollectDeclared(const CookContext& context,
                             Span<const UniquePtr<LevelEmbedSource>> embedded,
                             const LevelEmbedSource* skipped, Array<AssetId>& out) noexcept {
    if (auto copied = out.TryAppend(context.derivedAssets); !copied) {
        return copied;
    }

    for (const UniquePtr<LevelEmbedSource>& source : embedded) {
        if (source.Get() == skipped) {
            continue;
        }

        auto collected = DeclaredEdges(context).ForEach(
            source->context.entry->id,
            [&](AssetId derived) noexcept { return out.TryPushBack(derived); });
        if (!collected) {
            return collected;
        }
    }

    SortUnique(out);
    return Result<void>::Success();
}

// 구운 안쪽 레벨의 id 목록이다(진단 문구용).
Result<void> ListEmbedded(Span<const UniquePtr<LevelEmbedSource>> embedded,
                          StringBuilderBase& out) noexcept {
    for (usize index = 0; index < embedded.Size(); ++index) {
        if (auto appended = out.TryAppendFormat("{}{}", index == 0 ? "" : ", ",
                                                embedded[index]->context.entry->id.value);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

// 저장 태그에 없는 파생 에셋 하나를 로그로 알린다. 구운 레벨이 있으면 낡은 것이 그 가운데 하나일 수
// 있으므로 함께 적는다.
Result<void> LogUndeclared(AssetId level, AssetId derived,
                           Span<const UniquePtr<LevelEmbedSource>> embedded,
                           Allocator& allocator) noexcept {
    if (embedded.IsEmpty()) {
        Log::Warning(LogLevelDerivedAssets,
                     "Level {Level} uses the derived asset {Derived}, but the saved tags of the "
                     "level do not declare it, so it is not cooked; save the level again",
                     level.value, derived.value);
        return Result<void>::Success();
    }

    StringBuilder<256> list(allocator);
    if (auto listed = ListEmbedded(embedded, list); !listed) {
        return listed;
    }

    Log::Warning(LogLevelDerivedAssets,
                 "Level {Level} uses the derived asset {Derived}, but neither its saved tags nor "
                 "those of its embedded levels ({Embedded}) declare it, so it is not cooked; save "
                 "the level that holds the object again",
                 level.value, derived.value, list.View());
    return Result<void>::Success();
}

// 본문이 선언했지만 저장 태그에 없는 파생 에셋마다 경고 하나를 남긴다.
Result<void> NoteUndeclared(const LevelBodyDerivedAssets& found,
                            Span<const UniquePtr<LevelEmbedSource>> embedded,
                            Span<const AssetId> declared) noexcept {
    CookContext& context = *found.context;
    Array<AssetId> missing(*context.allocator);
    for (const Array<AssetId>& body : found.bodies) {
        for (const AssetId& id : body) {
            if (Contains(declared, id)) {
                continue;
            }

            if (auto pushed = missing.TryPushBack(id); !pushed) {
                return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    SortUnique(missing);
    for (const AssetId& id : missing) {
        if (auto logged = LogUndeclared(context.entry->id, id, embedded, *context.allocator);
            !logged) {
            return LevelCookFail(context, AssetDiagnosticCode::None, logged.Error());
        }

        if (auto noted = PushLevelCookWarning(context, AssetDiagnosticCode::StaleIndexTags, id,
                                              ErrorCode::None);
            !noted) {
            return LevelCookFail(context, AssetDiagnosticCode::None, noted.Error());
        }
    }

    return Result<void>::Success();
}

// 참조로 적을 파생 에셋의 대표 에셋을 찾는다. 내용은 만들지 않는다. 만들지 못하는 것은 그 에셋
// 자신의 쿠킹이 알린다(레벨보다 먼저 쿠킹한다). 원본이 이 레벨이거나 큰 에셋이어도 여기서 다시 열지
// 않는다.
Result<ObjectHandle> OpenDerived(CookContext& context, AssetId derived) noexcept {
    using Opened = Result<ObjectHandle>;
    AssetDiagnostic opened;
    auto package = context.dependencies->OpenForReference(derived, &opened);
    if (!package) {
        return Opened::Failure(
            LevelCookFail(context, opened.code, package.Error(), derived).Error());
    }

    auto target = context.registry->FindChild(context.access, package.Value(), StringView());
    if (!target) {
        return Opened::Failure(
            LevelCookFail(context, AssetDiagnosticCode::MissingDependency, target.Error(), derived)
                .Error());
    }

    return target;
}

Result<void> AddToCell(AssetId derived, StreamingCellRecord& cell) noexcept {
    SoftObjectRef<> value(cell.assets.GetAllocator());
    if (auto assigned = value.TryAssign(derived, StringView()); !assigned) {
        return assigned;
    }

    return cell.assets.TryPushBack(Move(value));
}

} // namespace level_derived_asset_cook

Result<void> CollectBodyDerivedAssets(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      Span<const ObjectHandle> nodes, void* user) noexcept {
    LevelBodyDerivedAssets& found = *static_cast<LevelBodyDerivedAssets*>(user);
    const CookContext& context = *found.context;
    Allocator& allocator = *context.allocator;
    LevelNodeTagSink sink(allocator);
    if (auto collected =
            CollectLevelNodeTags(allocator, *context.hooks, registry, access, nodes, sink);
        !collected) {
        return collected;
    }

    Array<AssetId> body(allocator);
    const usize prefix = DerivedAssetTagPrefix.ByteCount();
    for (const LevelNodeTag& tag : sink.Tags()) {
        const StringView key = tag.key.View();
        if (!IsDerivedAssetTagKey(key)) {
            continue;
        }

        // 이 프로파일이 쿠킹하지 않는 것은 저장 태그에서도 빠졌다. 남기면 선언하지 않았다고
        // 경고한다.
        const StringView generator = key.SliceBytes(prefix, key.ByteCount() - prefix);
        if (!level_derived_asset_cook::DeclaredEdges(context).CooksGenerator(generator)) {
            continue;
        }

        auto id = DerivedAssetId({generator, tag.asset.asset, tag.value.View()});
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        if (auto pushed = body.TryPushBack(id.Value()); !pushed) {
            return pushed;
        }
    }

    level_derived_asset_cook::SortUnique(body);
    return found.bodies.TryPushBack(Move(body));
}

Result<void> PlaceLevelDerivedAssets(const LevelBodyDerivedAssets& found,
                                     Span<const UniquePtr<LevelEmbedSource>> embedded,
                                     const LevelEmbedSource* hlod, Array<ObjectHandle>& references,
                                     Array<StreamingCellRecord>& cells) noexcept {
    using namespace level_derived_asset_cook;
    CookContext& context = *found.context;
    Array<AssetId> declared(*context.allocator);
    if (auto collected = CollectDeclared(context, embedded, nullptr, declared); !collected) {
        return LevelCookFail(context, AssetDiagnosticCode::None, collected.Error());
    }

    // HLOD 레벨이 아닌 레벨이 선언한 것이다.
    Array<AssetId> ordinary(*context.allocator);
    if (hlod != nullptr) {
        if (auto collected = CollectDeclared(context, embedded, hlod, ordinary); !collected) {
            return LevelCookFail(context, AssetDiagnosticCode::None, collected.Error());
        }
    }

    if (auto noted = NoteUndeclared(found, embedded, declared.View()); !noted) {
        return noted;
    }

    for (const AssetId& derived : declared) {
        auto target = OpenDerived(context, derived);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        bool inCell = false;
        for (usize index = 1; index < found.bodies.Size(); ++index) {
            if (!Contains(found.bodies[index].View(), derived)) {
                continue;
            }

            inCell = true;
            if (auto added = AddToCell(derived, cells[index - 1]); !added) {
                return LevelCookFail(context, AssetDiagnosticCode::None, added.Error());
            }
        }

        const bool inMain = !found.bodies.IsEmpty() && Contains(found.bodies[0].View(), derived);
        const bool unused =
            hlod != nullptr && !inMain && !inCell && !Contains(ordinary.View(), derived);
        if ((inCell && !inMain) || unused) {
            continue;
        }

        if (auto pushed = references.TryPushBack(target.Value()); !pushed) {
            return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::level_detail
