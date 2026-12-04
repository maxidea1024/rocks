#include <Core/Guid.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Object/ConstructionContext.h>
#include <World/Level.generated.h>

// 레벨 패키지 편집기 도구다(Docs/Design/LevelPackage 2.4·3.2절).
namespace rocks {

namespace {

// 새 레벨 본문을 만드는 임시 Registry의 문맥 값이다(다른 Registry와 겹치지 않는 표지).
constexpr ContextId NewLevelRegistryContext{0x4e45574c45564cull, 1};

// Guid 표준 문자열(36자)을 담는 칸이다.
constexpr usize GuidTextBytes = 40;

// value를 10진 문자열로 buffer에 쓰고 그 view를 돌려준다.
StringView Decimal(uint32 value, char (&buffer)[16]) noexcept {
    usize at = sizeof(buffer);
    do {
        buffer[--at] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);

    return StringView(buffer + at, sizeof(buffer) - at);
}

Result<void> LevelTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto asset = context.registry.Resolve<LevelAsset>(context.access, context.object);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto value = asset.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    char objects[16];
    char actors[16];
    if (auto added = sink.Add(LevelObjectsTagKey, Decimal(value.Value()->objectCount, objects));
        !added) {
        return added;
    }

    if (auto added = sink.Add(LevelActorsTagKey, Decimal(value.Value()->actorCount, actors));
        !added) {
        return added;
    }

    for (const LevelBodyType& row : value.Value()->bodyTypes) {
        char storage[GuidTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", row.type); !formatted) {
            return formatted;
        }

        if (auto added = sink.Add(LevelBodyTypeTagKey, text.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

template <class T>
Result<T> Fail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error, AssetId asset,
               AssetId related = {}) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = code;
        failure->error = error;
        failure->asset = asset;
        failure->related = related;
    }

    return Result<T>::Failure(error);
}

// 새 레벨 본문 필드 쓰기의 입력이다.
struct NewLevelFields {
    BulkDataRef body;
    const LevelBodyDescription* description = nullptr;
    uint32 actorCount = 0;
};

Result<void> WriteNewLevelFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle asset, void* user) noexcept {
    const NewLevelFields& fields = *static_cast<const NewLevelFields*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    LevelAsset& level = *value.Value();
    level.body = fields.body;
    level.bodyTypes.Clear();
    level.bodySubobjects.Clear();
    if (auto copied = level.bodyTypes.TryAppend(fields.description->types.View()); !copied) {
        return copied;
    }

    if (auto copied = level.bodySubobjects.TryAppend(fields.description->subobjects.View());
        !copied) {
        return copied;
    }

    level.objectCount = fields.description->objectCount;
    level.actorCount = fields.actorCount;
    return Result<void>::Success();
}

} // namespace

Result<AssetTypeHookRegistration> RegisterLevelAssetHooks(AssetTypeHookTable& table) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &LevelTags;
    hooks.valueGraphRepresentative = true;
    return table.Register(GeneratedType<LevelAsset>::Id(), hooks);
}

Result<void> ClassifyLevelReferences(Allocator& allocator, const AssetIndex& index,
                                     const AssetTypeHookTable& hooks,
                                     Span<const LevelBodySoftUse> uses,
                                     Array<LevelReferenceRow>& out,
                                     AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(uses.Size()); !reserved) {
        return reserved;
    }

    for (const LevelBodySoftUse& use : uses) {
        LevelReferenceRow row(allocator);
        if (auto copied = row.value.TryAssign(use.value); !copied) {
            return copied;
        }

        row.required = use.required;
        auto entry = index.FindById(use.value.asset);
        if (!entry) {
            if (entry.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(entry.Error());
            }

            if (use.required) {
                return Fail<void>(failure, AssetDiagnosticCode::MissingDependency,
                                  ErrorCode::NotFound, AssetId{}, use.value.asset);
            }

            row.issue = LevelReferenceIssue::Missing;
            (void)out.TryPushBack(Move(row));
            continue;
        }

        auto valueGraph = hooks.IsValueGraphRepresentative(entry.Value()->type);
        if (!valueGraph && valueGraph.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(valueGraph.Error());
        }

        const bool level = valueGraph && valueGraph.Value();
        if (level) {
            row.kind = use.plain || use.lazy ? LevelReferenceKind::Soft : LevelReferenceKind::None;
        } else if (use.plain) {
            row.kind = LevelReferenceKind::Hard;
        } else if (use.lazy) {
            row.kind = LevelReferenceKind::Soft;
        } else {
            row.kind = LevelReferenceKind::EditorOnly;
        }

        (void)out.TryPushBack(Move(row));
    }

    return Result<void>::Success();
}

Result<ObjectHandle> NewLevelAsset(Allocator& allocator, EditorPackageSet& set, TypeRegistry& types,
                                   const LogicalPath& path, AssetId id,
                                   AssetDiagnostic* failure) noexcept {
    // 빈 Level 하나의 본문(정책 없는 임시 Registry — World 장부 밖).
    LevelBodyEncodeResult encoded(allocator);
    {
        ObjectRegistry temporary(allocator, types, NewLevelRegistryContext);
        const ObjectAccessContext access = temporary.OwnerAccess();
        ErrorCode error = ErrorCode::None;
        {
            auto level = temporary.NewObject<Level>(access, GeneratedType<Level>::Id());
            if (!level) {
                error = level.Error();
            } else if (auto made = EncodeLevelBody(allocator, temporary, types, access,
                                                   level.Value().Handle(), LevelSaveConfig::Editor,
                                                   encoded);
                       !made) {
                error = made.Error();
            }
        }

        if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
            error = closed.Error();
        }

        if (error != ErrorCode::None) {
            return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, error, id);
        }
    }

    auto package = set.Create(path, GeneratedType<LevelAsset>::Id(), id, failure);
    if (!package) {
        return package;
    }

    AssetId created = id;
    {
        auto representative =
            set.Registry().FindChild(set.Registry().OwnerAccess(), package.Value(), StringView());
        if (!representative) {
            return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, representative.Error(),
                                      id);
        }

        auto asset = set.Registry().Resolve<LevelAsset>(set.Registry().OwnerAccess(),
                                                        representative.Value());
        if (!asset) {
            return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, asset.Error(), id);
        }

        created = asset.Value().Get().Value()->Id();
    }

    auto body = set.StageBulk(created, Move(encoded.bytes));
    if (!body) {
        return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, body.Error(), created);
    }

    NewLevelFields fields;
    fields.body = body.Value();
    fields.description = &encoded.description;
    fields.actorCount = encoded.actorCount;
    if (auto written = set.WriteSaveFields(created, &WriteNewLevelFields, &fields); !written) {
        return Fail<ObjectHandle>(failure, AssetDiagnosticCode::None, written.Error(), created);
    }

    return package;
}

} // namespace rocks
