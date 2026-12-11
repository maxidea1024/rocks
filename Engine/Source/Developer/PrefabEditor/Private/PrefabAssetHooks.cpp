#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/ConstructionContext.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabAssetHooks.h>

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

// 복제가 다시 인코딩할 때 Component 노드의 NodeGuid를 원본 nodeInfo에서 찾는다(해석한 노드 handle →
// 노드 번호 — 본문 노드 순서).
struct DuplicateGuids {
    explicit DuplicateGuids(Allocator& allocator) noexcept : index(allocator) {
    }

    HashMap<ObjectHandle, uint32> index;
    Span<const PrefabNodeInfo> info;

    // nodes(Stage 노드 순서)의 색인을 만든다. 오류: 할당 실패.
    Result<void> Build(Span<const ObjectHandle> nodes) noexcept {
        if (!index.Reserve(nodes.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize node = 0; node < nodes.Size(); ++node) {
            if (auto inserted = index.Insert(nodes[node], static_cast<uint32>(node)); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return Result<void>::Success();
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const DuplicateGuids*>(user);
        const uint32* found = self->index.Find(node);
        if (found == nullptr || *found >= self->info.Size()) {
            return Result<Guid>::Failure(ErrorCode::NotFound);
        }

        return Result<Guid>::Success(self->info[*found].node);
    }
};

// 복제 실패 원인을 남긴다(sink는 오류만 받는다 — 조용히 실패하지 않는다).
Result<void> DuplicateFailed(AssetId original, const char* step, ErrorCode error) noexcept {
    Log::Error(LogPrefabDuplicate, "Prefab {Prefab} duplicate failed while {Step}: {Error}",
               original.value, step, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// PrefabAsset 복제 hook이다(11.4절). 원본 본문을 정책 없는 임시 Registry로 해석하고(모든 root):
//   1. 자기 참조를 표지로 바꿔 다시 인코딩해 원본 contentRevision과 같은지 본다(정규화 —
//      ComputePrefabNormalizedRevision, 노드 정보도 원본과 같아야 한다). 자기 참조가 없으면 사본
//      본문은 원본 그대로라 bulk를 바꾸지 않는다.
//   2. 같으면 원본 자신을 가리키는 Soft 값을 사본 id로 바꿔 다시 인코딩한 본문으로 사본 bulk를
//      바꾼다. 다르면(저장 뒤 graph writer·클래스 배치·기본값이 바뀌어 같은 값이 다른 byte가 된다 —
//      사본 contentRevision이 본문과 어긋난다) Unsupported와 "원본을 다시 저장" 로그다.
// NodeGuid는 바꾸지 않는다(원본 nodeInfo — 주소는 원형마다라 겹쳐도 된다). 의존 표는 그대로다
// (자기 대상은 의존에 넣지 않는다). 모르는 타입은 건너뛰지 않는다(NotFound). 구성 칸(base·
// overrides·nested·crossReferences)은 그대로 옮기고(행의 referrer·대상 주소는 본문 노드 번호·중첩
// NodeGuid라 그대로 맞다) revision은 v2(구성 포함)로 대조한다(Docs/Design/Prefab 15.29.3절).
Result<void> DuplicatePrefab(const AssetTypeHookContext& context,
                             AssetDuplicateSink& sink) noexcept {
    ObjectRegistry& registry = context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    BulkDataRef body{};
    AssetId original{};
    ContentHash revision{};
    Array<PrefabNodeInfo> info(allocator);
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    // 구성 칸 사본이다(revision v2 대조 — 사본 칸은 복제가 그대로 옮긴다, 15.29.3절).
    AssetId base{};
    PrefabOverrideSet overrides(allocator);
    Array<PrefabPlacement> nested(allocator);
    Array<PrefabCrossReference> crossReferences(allocator);
    // 주소 별칭 사본이다(revision의 별칭 칸 — Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절).
    Array<PrefabNodeAlias> aliases(allocator);
    // 접두 별칭 사본이다(revision의 접두 별칭 칸 — 24-Pf7e3OneLevel 16.33.12절).
    Array<PrefabPathAlias> pathAliases(allocator);
    {
        auto asset = registry.Resolve<PrefabAsset>(context.access, context.object);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto value = asset.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const PrefabAsset& prefab = *value.Value();
        body = prefab.body;
        original = prefab.Id();
        revision = prefab.contentRevision;
        base = prefab.base.asset;
        bool copied = info.TryAppend(prefab.nodeInfo.View()) &&
                      types.TryAppend(prefab.bodyTypes.View()) &&
                      subobjects.TryAppend(prefab.bodySubobjects.View()) &&
                      CopyPrefabOverrideSet(prefab.overrides, overrides) &&
                      nested.TryReserve(prefab.nested.Size()) &&
                      crossReferences.TryReserve(prefab.crossReferences.Size()) &&
                      aliases.TryReserve(prefab.aliases.Size()) &&
                      pathAliases.TryReserve(prefab.pathAliases.Size());
        for (usize index = 0; copied && index < prefab.nested.Size(); ++index) {
            PrefabPlacement placement(allocator);
            copied = GeneratedType<PrefabPlacement>::CopyValue(placement, prefab.nested[index],
                                                               allocator) &&
                     nested.TryPushBack(Move(placement));
        }

        for (usize index = 0; copied && index < prefab.crossReferences.Size(); ++index) {
            PrefabCrossReference row(allocator);
            copied = GeneratedType<PrefabCrossReference>::CopyValue(
                         row, prefab.crossReferences[index], allocator) &&
                     crossReferences.TryPushBack(Move(row));
        }

        for (usize index = 0; copied && index < prefab.aliases.Size(); ++index) {
            PrefabNodeAlias alias(allocator);
            copied = GeneratedType<PrefabNodeAlias>::CopyValue(alias, prefab.aliases[index],
                                                               allocator) &&
                     aliases.TryPushBack(Move(alias));
        }

        for (usize index = 0; copied && index < prefab.pathAliases.Size(); ++index) {
            PrefabPathAlias alias(allocator);
            copied = GeneratedType<PrefabPathAlias>::CopyValue(alias, prefab.pathAliases[index],
                                                               allocator) &&
                     pathAliases.TryPushBack(Move(alias));
        }

        if (!copied) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const PrefabCompositionView composition{base,           &overrides,
                                            nested.View(),  crossReferences.View(),
                                            aliases.View(), pathAliases.View()};

    // 저장 전 빈 프리팹은 본문이 없다 — 바꿀 것이 없다.
    if (info.IsEmpty()) {
        return Result<void>::Success();
    }

    auto bytes = sink.ReadBulk(body);
    if (!bytes) {
        return DuplicateFailed(original, "reading the body", bytes.Error());
    }

    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadGraphNodeTable(allocator, bytes.Value(), MakePrefabGraphLimits(), table);
        !read) {
        return DuplicateFailed(original, "reading the body node table", read.Error());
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
    bool selfReference = false;
    bool stale = false;
    ErrorCode error = ErrorCode::None;
    const char* step = "loading the body";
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
                DuplicateGuids guids(allocator);
                guids.info = info.View();
                if (auto committed = CommitWorldBody(*stage.Value(), transaction, rootNodes.View(),
                                                     held.View(), {});
                    !committed) {
                    transaction.Rollback();
                    error = committed.Error();
                } else if (!roots.TryReserve(held.Size())) {
                    error = ErrorCode::OutOfMemory;
                } else if (auto indexed = guids.Build(stage.Value()->Nodes()); !indexed) {
                    error = indexed.Error();
                } else {
                    for (const RootRef<Object>& root : held) {
                        (void)roots.TryPushBack(root.Handle());
                    }

                    const PrefabNodeGuids lookup{&DuplicateGuids::Lookup, &guids};
                    // 본문 SoftEntityId가 가리키는 중첩 Entity는 임시 Registry에 없다 — 저장 때
                    // 검사했으므로 다시 인코딩은 그 검사를 건너뛴다(행 자리는 본문에 이미 null).
                    PrefabNestedTargets trusted(allocator);
                    trusted.TrustSoftEntities();
                    const PrefabNestedTargets* nested =
                        composition.nested.IsEmpty() ? nullptr : &trusted;
                    step = "checking the content revision";
                    auto normalized = ComputePrefabNormalizedRevision(
                        allocator, temporary, context.types, access, roots.View(), lookup, original,
                        info.View(), composition, nullptr, nested);
                    if (!normalized) {
                        error = normalized.Error();
                    } else if (normalized.Value().selfReference) {
                        selfReference = true;
                        stale = !(normalized.Value().contentRevision == revision);
                        if (!stale) {
                            step = "encoding the copy body";
                            if (auto made = EncodePrefabBody(
                                    allocator, temporary, context.types, access, roots.View(),
                                    lookup, encoded, nullptr,
                                    WorldBodySoftRewrite{original, context.asset}, nested);
                                !made) {
                                error = made.Error();
                            }
                        }
                    }
                }

                for (RootRef<Object>& root : held) {
                    root.Reset();
                }
            }
        }

        if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
            error = closed.Error();
            step = "closing the temporary registry";
        }
    }

    if (error != ErrorCode::None) {
        return DuplicateFailed(original, step, error);
    }

    if (stale) {
        Log::Error(LogPrefabDuplicate,
                   "Prefab {Prefab} body no longer encodes to its saved content revision (class "
                   "layouts, defaults or the body format changed since it was saved); save it "
                   "again before duplicating it",
                   original.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!selfReference) {
        return Result<void>::Success();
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
