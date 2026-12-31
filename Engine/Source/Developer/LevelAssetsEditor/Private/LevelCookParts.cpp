#include "LevelCookParts.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ObjectRegistry.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

namespace rocks::level_detail {

namespace level_cook_parts {

constexpr LogCategory LogLevelCookParts{"LevelAssets"};

Result<void> AppendSoft(const SoftObjectRef<>& value, Array<SoftObjectRef<>>& out) noexcept {
    SoftObjectRef<> copy(out.GetAllocator());
    if (auto assigned = copy.TryAssign(value); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(copy));
}

} // namespace level_cook_parts

Result<void> LevelCookFail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                           AssetId related) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
    }

    return Result<void>::Failure(error);
}

Result<void> LevelCookFail(CookContext& context, AssetDiagnosticCode code,
                           ErrorCode error) noexcept {
    return LevelCookFail(context, code, error, AssetId{});
}

Result<void> PushLevelCookWarning(CookContext& context, AssetDiagnosticCode code, AssetId related,
                                  ErrorCode error) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.code = code;
    warning.warning = true;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    warning.related = related;
    warning.error = error;
    return context.warnings->TryPushBack(warning);
}

Result<void> LevelCookReferenceReader::ReadDependencies() noexcept {
    if (dependenciesRead_) {
        return Result<void>::Success();
    }

    dependenciesRead_ = true;
    return AddLevel(*context_.entry);
}

Result<void> LevelCookReferenceReader::AddLevel(const AssetIndexEntry& entry) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        const bool hard = dependency.kind == PackageDependencyKind::Hard;
        if (!hard && dependency.kind != PackageDependencyKind::Soft) {
            continue;
        }

        if (bool* known = dependencies_.Find(dependency.asset.value)) {
            *known = *known || hard;
            continue;
        }

        if (auto inserted = dependencies_.Insert(dependency.asset.value, hard); !inserted) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, inserted.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> AppendCookedBodyTypes(CookContext& context, Span<const TypeId> placementTypes,
                                   const LevelBodyEncodeResult& body) noexcept {
    if (context.bodyTypes == nullptr) {
        return Result<void>::Success();
    }

    Array<TypeId>& out = *context.bodyTypes;
    for (const WorldBodyType& row : body.description.types) {
        if (auto pushed = out.TryPushBack(row.type); !pushed) {
            return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    if (!out.TryAppend(body.classUses.View()) || !out.TryAppend(placementTypes)) {
        return LevelCookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> LevelCookReferenceReader::AddScriptAssets(const ScriptClassCookSource* scripts,
                                                       Span<const TypeId> placementTypes,
                                                       LevelBodyEncodeResult& body) noexcept {
    if (scripts == nullptr) {
        return Result<void>::Success();
    }

    if (auto read = ReadDependencies(); !read) {
        return read;
    }

    Allocator& allocator = *context_.allocator;
    Array<TypeId> types(allocator);
    if (auto reserved = types.TryReserve(body.description.types.Size() + body.classUses.Size() +
                                         placementTypes.Size());
        !reserved) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, reserved.Error());
    }

    // 자리는 위에서 잡았다.
    for (const WorldBodyType& type : body.description.types) {
        (void)types.TryPushBack(type.type);
    }

    (void)types.TryAppend(body.classUses.View());
    (void)types.TryAppend(placementTypes);
    SortLevelTypes(types);
    Array<AssetId> assets(allocator);
    for (const TypeId& type : types) {
        if (auto appended = scripts->AppendClassAssets(type, assets); !appended) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, appended.Error());
        }
    }

    Array<SoftObjectRef<>> values(allocator);
    for (const AssetId asset : assets) {
        if (bool* known = dependencies_.Find(asset.value)) {
            *known = true;
        } else if (auto inserted = dependencies_.Insert(asset.value, true); !inserted) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, inserted.Error());
        }

        SoftObjectRef<> value(allocator);
        value.asset = asset;
        if (auto pushed = values.TryPushBack(Move(value)); !pushed) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 본문 값과 같은 정렬·병합 규칙이다(본문이 Soft로만 쓰던 에셋도 Hard가 된다).
    if (auto merged = AddWorldBodyPlainSoftUses(values.View(), body.softUses); !merged) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, merged.Error());
    }

    return Result<void>::Success();
}

// 저장한 의존에 asset이 있는지다(soft면 Hard·Soft, 아니면 Hard만).
bool LevelCookReferenceReader::HasDependency(AssetId asset, bool soft) const noexcept {
    const bool* hard = dependencies_.Find(asset.value);
    return hard != nullptr && (soft || *hard);
}

Result<void> LevelCookReferenceReader::NoteMissing(const SoftObjectRef<>& value,
                                                   usize known) noexcept {
    const AssetId asset = value.asset;
    // 앞 본문이 이미 알린 대상이다.
    for (usize index = 0; index < known; ++index) {
        if (missing_[index] == asset) {
            return Result<void>::Success();
        }
    }

    Log::Warning(level_cook_parts::LogLevelCookParts,
                 "Level {Level} references '{Path}' of asset {Target}, which the cook index or the "
                 "asset does not contain; it is left out of the dependencies",
                 context_.entry->id.value, value.objectPath.View(), asset.value);
    if (auto pushed = missing_.TryPushBack(asset); !pushed) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, pushed.Error());
    }

    if (auto pushed = PushLevelCookWarning(context_, AssetDiagnosticCode::MissingDependency, asset,
                                           ErrorCode::None);
        !pushed) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, pushed.Error());
    }

    return Result<void>::Success();
}

// Hard 대상은 쿠커가 연 의존 패키지의 객체다(주 본문은 쿠킹 패키지에 import로 쓴다).
Result<ObjectHandle> LevelCookReferenceReader::FindTarget(const SoftObjectRef<>& value) noexcept {
    ObjectRegistry& registry = *context_.registry;
    AssetDiagnostic opened;
    auto package = context_.dependencies->Open(value.asset, &opened);
    if (!package) {
        (void)LevelCookFail(context_, opened.code, package.Error(), value.asset);
        return Result<ObjectHandle>::Failure(package.Error());
    }

    auto target =
        value.objectPath.ByteCount() == 0
            ? registry.FindChild(context_.access, package.Value(), StringView())
            : registry.FindObject(context_.access, package.Value(), value.objectPath.View());
    if (!target && target.Error() == ErrorCode::NotFound) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    if (!target) {
        (void)LevelCookFail(context_, AssetDiagnosticCode::MissingDependency, target.Error(),
                            value.asset);
    }

    return target;
}

Result<void> LevelCookReferenceReader::AddHard(const SoftObjectRef<>& value, ObjectHandle target,
                                               LevelCookReferences& out) noexcept {
    auto pushed = out.targets.TryPushBack(target);
    if (pushed) {
        pushed = level_cook_parts::AppendSoft(value, out.assets);
    }

    if (!pushed) {
        return LevelCookFail(context_, AssetDiagnosticCode::None, pushed.Error());
    }

    return Result<void>::Success();
}

Result<void> LevelCookReferenceReader::Read(Span<const WorldBodySoftUse> uses,
                                            LevelCookReferences& out) noexcept {
    out.targets.Clear();
    out.assets.Clear();
    out.soft.Clear();
    if (auto read = ReadDependencies(); !read) {
        return read;
    }

    Array<WorldBodyReferenceRow> rows(*context_.allocator);
    AssetDiagnostic classified;
    if (auto done =
            ClassifyWorldBodyReferences(*context_.allocator, *context_.index, uses,
                                        LevelReferenceRules(context_.entry->id), rows, &classified);
        !done) {
        return LevelCookFail(context_, classified.code, done.Error(), classified.related);
    }

    const usize known = missing_.Size();
    for (const WorldBodyReferenceRow& row : rows) {
        if (row.issue == WorldBodyReferenceIssue::Missing) {
            if (auto noted = NoteMissing(row.value, known); !noted) {
                return noted;
            }

            continue;
        }

        const bool soft = row.kind == WorldBodyReferenceKind::Soft;
        if (row.kind != WorldBodyReferenceKind::Hard && !soft) {
            continue;
        }

        // 에셋은 있는데 안쪽 객체가 없으면 저장이 Soft로 남겼다. 없는 대상과 같이
        // 다룬다(LevelPackage 2.4절).
        const bool isListed = HasDependency(row.value.asset, soft);
        const bool mayBeLost = !soft && !row.required && row.value.objectPath.ByteCount() != 0 &&
                               HasDependency(row.value.asset, true);
        ObjectHandle target{};
        if (!soft && (isListed || mayBeLost)) {
            auto found = FindTarget(row.value);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            target = found.Value();
            if (target.IsNull() && mayBeLost) {
                if (auto noted = NoteMissing(row.value, known); !noted) {
                    return noted;
                }

                continue;
            }
        }

        // 쿠킹 의존은 저장한 의존의 부분집합이다(LP4d — 쿠커 걷기·cookKey는 색인만 본다).
        if (!isListed) {
            Log::Error(level_cook_parts::LogLevelCookParts,
                       "Level {Level} uses asset {Target} that its saved dependency list does not "
                       "contain; resave the level to refresh its dependencies before cooking",
                       context_.entry->id.value, row.value.asset.value);
            return LevelCookFail(context_, AssetDiagnosticCode::MissingDependency,
                                 ErrorCode::NotFound, row.value.asset);
        }

        if (!soft) {
            if (target.IsNull()) {
                return LevelCookFail(context_, AssetDiagnosticCode::MissingDependency,
                                     ErrorCode::NotFound, row.value.asset);
            }

            if (auto added = AddHard(row.value, target, out); !added) {
                return added;
            }

            continue;
        }

        if (auto pushed = level_cook_parts::AppendSoft(row.value, out.soft); !pushed) {
            return LevelCookFail(context_, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<LevelCookBody> PlaceLevelCookBody(Span<const uint8> bytes, bool packBulk,
                                         Array<uint8>& packed,
                                         CookChainedBulkSource& bulk) noexcept {
    LevelCookBody body;
    Span<const uint8> stored = bytes;
    if (packBulk) {
        if (auto compressed = CompressWorldBodyBytes(bytes, MaxLevelBodyBytes, packed);
            !compressed) {
            return Result<LevelCookBody>::Failure(compressed.Error());
        }

        stored = packed.View();
        body.codec = WorldBodyCodec::Zstd;
        body.rawBytes = bytes.Size();
    }

    auto added = bulk.Add(stored, PackageBulkPlacement::Sidecar);
    if (!added) {
        return Result<LevelCookBody>::Failure(added.Error());
    }

    body.data = added.Value();
    return Result<LevelCookBody>::Success(body);
}

} // namespace rocks::level_detail
