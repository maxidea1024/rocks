#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabEditing.h>
#include <World/Actor.generated.h>

// 편집기 프리팹 저장이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절 PF2c).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabEditing{"Prefab"};

template <class T>
Result<T> PrefabEditFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                         AssetId asset) noexcept {
    if (failure != nullptr && failure->code == AssetDiagnosticCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<T>::Failure(error);
}

// 아래 단계가 진단을 채운 실패를 넘긴다(asset·error가 비었으면 채운다).
template <class T>
Result<T> PrefabEditForward(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr) {
        if (failure->error == ErrorCode::None) {
            failure->error = error;
        }

        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<T>::Failure(error);
}

// 저장 단계가 PrefabAsset에 쓰는 값이다(WriteSaveFields 입력).
struct PrefabSaveFields {
    BulkDataRef body{};
    const PrefabBodyEncodeResult* encoded = nullptr;
    Span<const ObjectHandle> hard;
    Span<const ObjectHandle> editorOnly;
    Span<const SoftObjectRef<>> soft;
    ContentHash contentRevision{};
};

Result<void> WritePrefabSaveFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle asset, void* user) noexcept {
    const PrefabSaveFields& fields = *static_cast<const PrefabSaveFields*>(user);
    auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    PrefabAsset& prefab = *pointer.Value();
    // 값 필드는 사본을 먼저 만들고(할당 실패면 아무것도 바꾸지 않는다) 이동으로 넣는다.
    Array<PrefabNodeInfo> nodeInfo(prefab.nodeInfo.GetAllocator());
    Array<WorldBodyType> types(prefab.bodyTypes.GetAllocator());
    Array<WorldBodySubobject> subobjects(prefab.bodySubobjects.GetAllocator());
    Array<SoftObjectRef<>> soft(prefab.softReferences.GetAllocator());
    if (!nodeInfo.TryAppend(fields.encoded->nodeInfo.View()) ||
        !types.TryAppend(fields.encoded->description.types.View()) ||
        !subobjects.TryAppend(fields.encoded->description.subobjects.View()) ||
        !soft.TryReserve(fields.soft.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoftObjectRef<>& value : fields.soft) {
        SoftObjectRef<> copy(soft.GetAllocator());
        if (auto assigned = copy.TryAssign(value); !assigned) {
            return assigned;
        }

        (void)soft.TryPushBack(Move(copy));
    }

    // 참조 배열은 옛 원소를 받아 두고 바꾼다 — 실패하면 옛 원소로 되돌린다(값 필드는 아직 그대로라
    // 객체가 옛 본문과 새 의존 표를 함께 갖지 않게 — EditorPackageSet WriteSaveFields 계약).
    Array<ObjectHandle> oldHard(types.GetAllocator());
    if (auto replaced = ReplaceReferenceArray(registry, access, asset, prefab.assetReferences,
                                              fields.hard, oldHard);
        !replaced) {
        return replaced;
    }

#if ROCKS_WITH_EDITOR_DATA
    Array<ObjectHandle> oldEditorOnly(types.GetAllocator());
    if (auto replaced = ReplaceReferenceArray(registry, access, asset, prefab.editorAssetReferences,
                                              fields.editorOnly, oldEditorOnly);
        !replaced) {
        (void)RestoreReferenceArray(registry, access, asset, prefab.assetReferences,
                                    oldHard.View());
        return replaced;
    }
#endif

    prefab.body = fields.body;
    prefab.nodeInfo = Move(nodeInfo);
    prefab.bodyTypes = Move(types);
    prefab.bodySubobjects = Move(subobjects);
    prefab.softReferences = Move(soft);
    prefab.objectCount = fields.encoded->description.objectCount;
    prefab.contentRevision = fields.contentRevision;
    return Result<void>::Success();
}

// id 패키지의 Package handle이다(열려 있지 않으면 연다).
Result<ObjectHandle> OpenPrefabPackage(EditorPackageSet& set, AssetId id,
                                       AssetDiagnostic* failure) noexcept {
    if (const EditorPackageInfo* info = set.Find(id)) {
        return Result<ObjectHandle>::Success(info->package);
    }

    return set.Open(id, nullptr, failure);
}

// roots의 Level 소속 판정이다.
enum class RootLevels : uint8 {
    // 이 World 장부의 Actor root가 모두 같은 Level이다.
    Same,
    // 서로 다른 Level의 Actor root가 있다.
    Different,
    // World Registry의 Actor인데 World 장부에 없다(바깥 생성 허가로 만들고 등록 전 — 이 World의
    // Actor가 아니다).
    Unregistered
};

// roots의 Level 소속을 본다(Actor가 아닌 root·다른 Registry·죽은 handle은 인코딩 입력 검사가 그
// 코드로 거부한다 — 여기서는 건너뛴다).
RootLevels CheckRootLevels(World& world, Span<const ObjectHandle> roots) noexcept {
    ObjectRegistry& objects = world.Objects();
    ObjectHandle level{};
    for (const ObjectHandle root : roots) {
        if (root.IsNull() || root.registry != objects.HandleDomain()) {
            continue;
        }

        auto owner = world.GetActorLevel(root);
        if (!owner) {
            auto type = objects.AcquireType(world.Access(), root);
            if (type) {
                auto actor =
                    objects.Types().IsA(type.Value().Schema().id, GeneratedType<Actor>::Id());
                if (actor && actor.Value()) {
                    return RootLevels::Unregistered;
                }
            }

            continue;
        }

        if (level.IsNull()) {
            level = owner.Value();
        } else if (!(level == owner.Value())) {
            return RootLevels::Different;
        }
    }

    return RootLevels::Same;
}

Result<PrefabSaveResult> SavePrefabImpl(Allocator& allocator, EditorPackageSet& set,
                                        AssetDatabaseLock& lock, World& world,
                                        Span<const ObjectHandle> roots,
                                        const PrefabNodeGuids& guids, AssetId asset,
                                        AssetDiagnostic* failure) noexcept {
    using Out = PrefabSaveResult;
    if (set.Index() == nullptr || set.Hooks() == nullptr || asset.IsNull()) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                   asset);
    }

    auto package = OpenPrefabPackage(set, asset, failure);
    if (!package) {
        return PrefabEditForward<Out>(failure, package.Error(), asset);
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    {
        auto representative = registry.FindChild(access, package.Value(), StringView());
        if (!representative) {
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, representative.Error(),
                                       asset);
        }

        auto type = registry.AcquireType(access, representative.Value());
        if (!type) {
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, type.Error(), asset);
        }

        if (type.Value().Schema().id != GeneratedType<PrefabAsset>::Id()) {
            Log::Error(LogPrefabEditing,
                       "Asset {Asset} is not a prefab; it cannot hold an "
                       "archetype",
                       asset.value);
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::TypeMismatch,
                                       ErrorCode::TypeMismatch, asset);
        }
    }

    // 읽기 전용 패키지는 메모리를 바꾸기 전에 거부한다(Save와 같은 진단 — LevelEditing과 같다).
    if (const EditorPackageInfo* info = set.Find(asset); info != nullptr && info->readOnly) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::NewerVersion,
                                   ErrorCode::Unsupported, asset);
    }

    // 안전 지점(06-World 6.3절): 미룬 일이 남았으면 저장하지 않는다(파괴 대기 Actor가 함께
    // 저장된다). 저장은 World를 바꾸지 않으므로 편집기가 Settle 뒤 다시 부른다.
    if (!world.IsSettled()) {
        Log::Warning(LogPrefabEditing,
                     "Prefab {Prefab} cannot be saved while the world has pending edits or "
                     "destroys; settle the world and save again",
                     asset.value);
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, asset);
    }

    if (const RootLevels levels = CheckRootLevels(world, roots); levels != RootLevels::Same) {
        if (levels == RootLevels::Different) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} roots belong to different levels; an archetype is made "
                       "from actors of one level",
                       asset.value);
        } else {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} has a root actor that is not registered in the world; an "
                       "archetype is made from actors of the world",
                       asset.value);
        }

        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                   ErrorCode::InvalidArgument, asset);
    }

    TypeRegistry& types = world.Objects().Types();
    PrefabBodyEncodeResult encoded(allocator);
    if (auto made = EncodePrefabBody(allocator, world.Objects(), types, world.Access(), roots,
                                     guids, encoded, failure);
        !made) {
        return PrefabEditForward<Out>(failure, made.Error(), asset);
    }

    if (auto checked = ValidatePrefabNodeInfo(allocator, encoded.bytes.View(),
                                              encoded.nodeInfo.View(), failure);
        !checked) {
        Log::Error(LogPrefabEditing, "Prefab {Prefab} node information does not match its body",
                   asset.value);
        return PrefabEditForward<Out>(failure, checked.Error(), asset);
    }

    // 의존 표(11.4절 — 공용 분류, 자기 자신은 None).
    WorldBodyDependencies dependencies(allocator);
    if (auto classified =
            ClassifyWorldBodyDependencies(allocator, set, asset, encoded.softUses.View(),
                                          PrefabReferenceRules(asset), dependencies, failure);
        !classified) {
        return PrefabEditForward<Out>(failure, classified.Error(), asset);
    }

    PrefabSaveResult result;
    result.objects = encoded.description.objectCount;
    result.roots = static_cast<uint32>(roots.Size());
    result.missingReferences = dependencies.missing;
    for (const WorldBodySoftUse& use : encoded.softUses) {
        result.selfReference = result.selfReference || use.value.asset == asset;
    }

    // contentRevision(11.4절 정규화): 자기 참조가 있으면 PrefabSelfReference로 바꾼 본문의
    // 해시다(복제가 자기 참조를 사본 id로 바꿔도 맞다). 두 번째 인코딩의 노드 정보는 저장할 노드
    // 정보와 같아야 한다(콜백 결정성).
    ContentHash revision{};
    if (result.selfReference) {
        auto normalized =
            ComputePrefabNormalizedRevision(allocator, world.Objects(), types, world.Access(),
                                            roots, guids, asset, encoded.nodeInfo.View(), failure);
        if (!normalized) {
            return PrefabEditForward<Out>(failure, normalized.Error(), asset);
        }

        revision = normalized.Value().contentRevision;
    } else {
        revision = ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
    }

    auto body = set.StageBulk(asset, Move(encoded.bytes));
    if (!body) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, body.Error(), asset);
    }

    PrefabSaveFields fields{body.Value(),
                            &encoded,
                            dependencies.hard.View(),
                            dependencies.editorOnly.View(),
                            dependencies.soft.View(),
                            revision};
    if (auto written = set.WriteSaveFields(asset, &WritePrefabSaveFields, &fields); !written) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, written.Error(), asset);
    }

    if (auto saved = set.Save(asset, lock, EditorSaveOptions{}, nullptr, failure); !saved) {
        return PrefabEditForward<Out>(failure, saved.Error(), asset);
    }

    return Result<Out>::Success(result);
}

} // namespace

WorldBodyReferenceRules PrefabReferenceRules(AssetId asset) noexcept {
    WorldBodyReferenceRules rules;
    rules.self = asset;
    return rules;
}

Result<PrefabSaveResult> SavePrefab(Allocator& allocator, EditorPackageSet& set,
                                    AssetDatabaseLock& lock, World& world,
                                    Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
                                    AssetId asset, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    return SavePrefabImpl(allocator, set, lock, world, roots, guids, asset, failure);
}

} // namespace rocks
