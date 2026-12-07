#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/ConstructionContext.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAssetHooks.h>
#include <Prefab/PrefabBody.h>

// PrefabAsset 에셋 hook이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabDuplicate{"PrefabDuplicate"};
// 복제가 본문을 해석하는 임시 Registry 문맥이다(World 장부 밖).
constexpr ContextId PrefabDuplicateRegistryContext{0x5052464455504cull, 1};
// Guid 표준 문자열 버퍼 크기다(36자 + 여유).
constexpr usize GuidTextBytes = 40;

Result<void> PrefabTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto asset = context.registry.Resolve<PrefabAsset>(context.access, context.object);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto value = asset.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    for (const WorldBodyType& row : value.Value()->bodyTypes) {
        char storage[GuidTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", row.type); !formatted) {
            return formatted;
        }

        if (auto added = sink.Add(PrefabBodyTypeTagKey, text.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 복제가 다시 인코딩할 때 Component 노드의 NodeGuid를 원본 nodeInfo에서 찾는다(해석한 노드 handle의
// 노드 번호 — 본문 노드 순서).
struct DuplicateGuids {
    Span<const ObjectHandle> nodes;
    Span<const PrefabNodeInfo> info;

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const DuplicateGuids*>(user);
        for (usize index = 0; index < self->nodes.Size() && index < self->info.Size(); ++index) {
            if (self->nodes[index] == node) {
                return Result<Guid>::Success(self->info[index].node);
            }
        }

        return Result<Guid>::Failure(ErrorCode::NotFound);
    }
};

// 다시 인코딩한 표가 원본 표와 같은지다(다르면 클래스 배치·기본값이 저장 뒤 바뀌었다).
bool SameTables(const WorldBodyDescription& description, Span<const WorldBodyType> types,
                Span<const WorldBodySubobject> subobjects, uint32 objectCount) noexcept {
    if (description.objectCount != objectCount || description.types.Size() != types.Size() ||
        description.subobjects.Size() != subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const WorldBodyType& made = description.types[index];
        if (made.type != types[index].type || made.schemaVersion != types[index].schemaVersion ||
            made.classDefaults != types[index].classDefaults) {
            return false;
        }
    }

    for (usize index = 0; index < subobjects.Size(); ++index) {
        const WorldBodySubobject& made = description.subobjects[index];
        if (made.owner != subobjects[index].owner ||
            made.subobject != subobjects[index].subobject ||
            made.defaults != subobjects[index].defaults) {
            return false;
        }
    }

    return true;
}

// PrefabAsset 복제 hook이다: 원본 본문을 정책 없는 임시 Registry로 해석하고(모든 root),
// 원본 자신을 가리키는 Soft 값을 사본 id로 바꿔 다시 인코딩한 뒤 사본의 본문 bulk를 바꾼다.
// NodeGuid는 바꾸지 않는다(원본 nodeInfo — 주소는 원형마다라 겹쳐도 된다). 의존 표는 그대로다
// (자기 대상은 의존에 넣지 않으므로 바뀌지 않는다). contentRevision은 자기 참조를 표지 id로 바꾼
// 본문의 해시라 사본에서도 맞다(11.4절). 모르는 타입은 건너뛰지 않는다(NotFound).
Result<void> DuplicatePrefab(const AssetTypeHookContext& context,
                             AssetDuplicateSink& sink) noexcept {
    ObjectRegistry& registry = context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    BulkDataRef body{};
    AssetId original{};
    uint32 objectCount = 0;
    Array<PrefabNodeInfo> info(allocator);
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    {
        auto asset = registry.Resolve<PrefabAsset>(context.access, context.object);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto value = asset.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        body = value.Value()->body;
        original = value.Value()->Id();
        objectCount = value.Value()->objectCount;
        if (!info.TryAppend(value.Value()->nodeInfo.View()) ||
            !types.TryAppend(value.Value()->bodyTypes.View()) ||
            !subobjects.TryAppend(value.Value()->bodySubobjects.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto bytes = sink.ReadBulk(body);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadGraphNodeTable(allocator, bytes.Value(), MakePrefabGraphLimits(), table);
        !read) {
        return read;
    }

    Array<uint32> rootNodes(allocator);
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].outer == 0 && !rootNodes.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<RootRef<Object>> held(allocator);
    if (!held.TryResize(rootNodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    PrefabBodyEncodeResult encoded(allocator);
    ErrorCode error = ErrorCode::None;
    {
        RegistryOptions options;
        options.names = registry.Names();
        ObjectRegistry temporary(allocator, context.types, PrefabDuplicateRegistryContext, options);
        const ObjectAccessContext access = temporary.OwnerAccess();
        {
            WorldBodyLoadOptions load;
            load.limits = MakePrefabGraphLimits();
            load.configuration = ClassDefaultsConfiguration::Editor;
            load.keepUnresolvedEventBindings = true;
            load.label = "Prefab body";
            auto stage = BeginWorldBody(allocator, temporary, context.types, access, bytes.Value(),
                                        WorldBodyTables{types.View(), subobjects.View()}, load);
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(temporary, access);
                Array<ObjectHandle> roots(allocator);
                if (auto committed = CommitWorldBody(*stage.Value(), transaction, rootNodes.View(),
                                                     held.View(), {});
                    !committed) {
                    transaction.Rollback();
                    error = committed.Error();
                } else if (!roots.TryReserve(held.Size())) {
                    error = ErrorCode::OutOfMemory;
                } else {
                    for (const RootRef<Object>& root : held) {
                        (void)roots.TryPushBack(root.Handle());
                    }

                    DuplicateGuids guids{stage.Value()->Nodes(), info.View()};
                    if (auto made = EncodePrefabBody(
                            allocator, temporary, context.types, access, roots.View(),
                            PrefabNodeGuids{&DuplicateGuids::Lookup, &guids}, encoded, nullptr,
                            WorldBodySoftRewrite{original, context.asset});
                        !made) {
                        error = made.Error();
                    }
                }

                for (RootRef<Object>& root : held) {
                    root.Reset();
                }
            }
        }

        if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
            error = closed.Error();
        }
    }

    if (error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    // 클래스 배치·기본값이 저장 뒤 바뀌었으면 다시 인코딩한 본문과 원본에서 옮기는 표가 어긋나
    // 사본이 열리지 않는다. 원본을 먼저 다시 저장하게 한다.
    if (!SameTables(encoded.description, types.View(), subobjects.View(), objectCount)) {
        Log::Error(LogPrefabDuplicate,
                   "Prefab {Prefab} was saved with class layouts or defaults that changed since; "
                   "save it again before duplicating it",
                   original.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return sink.ReplaceBulk(body, Move(encoded.bytes));
}

} // namespace

Result<AssetTypeHookRegistration> RegisterPrefabAssetHooks(AssetTypeHookTable& table) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &PrefabTags;
    hooks.duplicate = &DuplicatePrefab;
    hooks.valueGraphRepresentative = true;
    return table.Register(GeneratedType<PrefabAsset>::Id(), hooks);
}

} // namespace rocks
