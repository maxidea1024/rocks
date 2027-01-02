#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelAssets/LevelNodeTag.h>
#include <LevelAssetsEditor/LevelNodeTagSink.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabArchetypeCache.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabEditorArchetypes.h>
#include <WorldBodyEditor/WorldBodyClassUses.h>
#include <World/Actor.generated.h>
#include <World/RootTransformSaveSwap.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "PrefabNativeEditData.h"
#include "PrefabOverrideRecordTags.h"
#include "PrefabOverrideSoftUses.h"

// 편집기 프리팹 저장이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절 PF2c,
// 13-Pf6eEditor.ko.md 15.29.3절 PF6e1).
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

// 저장 단계가 PrefabAsset에 쓰는 값이다(WriteSaveFields 입력). encoded가 null이면 본문 칸을
// 비운다(중첩만 있는 prefab).
struct PrefabSaveFields {
    BulkDataRef body{};
    const PrefabBodyEncodeResult* encoded = nullptr;
    Span<const ObjectHandle> hard;
    Span<const ObjectHandle> editorOnly;
    Span<const SoftObjectRef<>> soft;
    ContentHash contentRevision{};
    AssetId base{};
    const PrefabOverrideSet* overrides = nullptr;
    Span<const PrefabPlacement> nested;
    Span<const PrefabCrossReference> crossReferences;
    Span<const PrefabNodeAlias> aliases;
    Span<const PrefabPathAlias> pathAliases;
    // 레벨 메시 묶음의 원본 레벨이다(아니면 0).
    AssetId meshBatchSource{};
    Span<const TypeId> classTypes;
    Span<const LevelNodeTag> recordTags;
};

// source의 깊은 사본을 out 끝에 붙인다(리플렉션 값 복사). 오류: 할당 실패.
template <class T>
Result<void> AppendCopy(const T& source, Array<T>& out) noexcept {
    T copy(out.GetAllocator());
    if (auto copied = GeneratedType<T>::CopyValue(copy, source, out.GetAllocator()); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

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
    Allocator& allocator = prefab.nodeInfo.GetAllocator();
    Array<PrefabNodeInfo> nodeInfo(allocator);
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    Array<SoftObjectRef<>> soft(allocator);
    SoftObjectRef<PrefabAsset> base(allocator);
    PrefabOverrideSet overrides(allocator);
    Array<PrefabPlacement> nested(allocator);
    Array<PrefabCrossReference> crossReferences(allocator);
    Array<PrefabNodeAlias> aliases(allocator);
    Array<PrefabPathAlias> pathAliases(allocator);
#if ROCKS_WITH_EDITOR_DATA
    Array<Guid> classTypes(allocator);
    if (auto copied = classTypes.TryAppend(fields.classTypes); !copied) {
        return copied;
    }

    Array<PrefabRecordTag> recordTags(allocator);
    for (const LevelNodeTag& tag : fields.recordTags) {
        PrefabRecordTag copy(allocator);
        if (!copy.key.TryAssign(tag.key.View()) || !copy.value.TryAssign(tag.value.View()) ||
            !recordTags.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }
#endif

    if (fields.encoded != nullptr &&
        (!nodeInfo.TryAppend(fields.encoded->nodeInfo.View()) ||
         !types.TryAppend(fields.encoded->description.types.View()) ||
         !subobjects.TryAppend(fields.encoded->description.subobjects.View()))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!soft.TryReserve(fields.soft.Size()) || !nested.TryReserve(fields.nested.Size()) ||
        !crossReferences.TryReserve(fields.crossReferences.Size()) ||
        !aliases.TryReserve(fields.aliases.Size()) ||
        !pathAliases.TryReserve(fields.pathAliases.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const SoftObjectRef<>& value : fields.soft) {
        SoftObjectRef<> copy(soft.GetAllocator());
        if (auto assigned = copy.TryAssign(value); !assigned) {
            return assigned;
        }

        (void)soft.TryPushBack(Move(copy));
    }

    if (auto assigned = base.TryAssign(fields.base, StringView()); !assigned) {
        return assigned;
    }

    if (fields.overrides != nullptr) {
        if (auto copied = CopyPrefabOverrideSet(*fields.overrides, overrides); !copied) {
            return copied;
        }
    }

    for (const PrefabPlacement& placement : fields.nested) {
        if (auto copied = AppendCopy(placement, nested); !copied) {
            return copied;
        }
    }

    for (const PrefabCrossReference& row : fields.crossReferences) {
        if (auto copied = AppendCopy(row, crossReferences); !copied) {
            return copied;
        }
    }

    for (const PrefabNodeAlias& alias : fields.aliases) {
        if (auto copied = AppendCopy(alias, aliases); !copied) {
            return copied;
        }
    }

    for (const PrefabPathAlias& alias : fields.pathAliases) {
        if (auto copied = AppendCopy(alias, pathAliases); !copied) {
            return copied;
        }
    }

    // 참조 배열은 옛 원소를 받아 두고 바꾼다 — 실패하면 옛 원소로 되돌린다(값 필드는 아직 그대로라
    // 객체가 옛 본문과 새 의존 표를 함께 갖지 않게 — EditorPackageSet WriteSaveFields 계약).
    Array<ObjectHandle> oldHard(allocator);
    if (auto replaced = ReplaceReferenceArray(registry, access, asset, prefab.assetReferences,
                                              fields.hard, oldHard);
        !replaced) {
        return replaced;
    }

#if ROCKS_WITH_EDITOR_DATA
    Array<ObjectHandle> oldEditorOnly(allocator);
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
    prefab.objectCount = fields.encoded != nullptr ? fields.encoded->description.objectCount : 0;
    prefab.contentRevision = fields.contentRevision;
    prefab.base = Move(base);
    prefab.overrides = Move(overrides);
    prefab.nested = Move(nested);
    prefab.crossReferences = Move(crossReferences);
    prefab.aliases = Move(aliases);
    prefab.pathAliases = Move(pathAliases);
#if ROCKS_WITH_EDITOR_DATA
    prefab.meshBatchSource = fields.meshBatchSource;
    prefab.classTypes = Move(classTypes);
    prefab.recordTags = Move(recordTags);
#endif
    return Result<void>::Success();
}

// 저장할 본문과 override의 값에서 색인 태그를 모은다(Docs/Design/Prefab 16.44절). 본문이 없으면
// body는 비어 있다.
Result<void> CollectRecordTags(Allocator& allocator, const AssetTypeHookTable& table,
                               Span<const uint8> body, const PrefabOverrideSet* overrides,
                               Span<const PrefabPlacement> nested,
                               LevelNodeTagSink& sink) noexcept {
    using prefab_editor_detail::CollectPrefabOverrideRecordTags;
    auto done = body.IsEmpty() ? Result<void>::Success()
                               : CollectLevelGraphRecordTags(allocator, table, body,
                                                             MakePrefabGraphLimits(), sink);
    if (done && overrides != nullptr) {
        done = CollectPrefabOverrideRecordTags(allocator, table, *overrides, sink);
    }

    for (usize index = 0; done && index < nested.Size(); ++index) {
        done = CollectPrefabOverrideRecordTags(allocator, table, nested[index].overrides, sink);
    }

    return done ? FinishLevelRecordTags(allocator, table, sink) : Move(done);
}

// 본문 root가 LevelMeshBatchActor 하나면 그 원본 레벨이다(35-Pf9cMeshBatch 16.43.4절 — 아니면 0).
// 오류: World 조회 오류.
Result<AssetId> FindMeshBatchSource(World& world, Span<const ObjectHandle> roots) noexcept {
#if ROCKS_WITH_EDITOR_DATA
    if (roots.Size() == 1) {
        auto type = world.Objects().AcquireType(world.Access(), roots[0]);
        if (!type) {
            return Result<AssetId>::Failure(type.Error());
        }

        if (type.Value().Schema().id == GeneratedType<LevelMeshBatchActor>::Id()) {
            return world.With<LevelMeshBatchActor>(
                roots[0], [](LevelMeshBatchActor& actor) noexcept {
                    return Result<AssetId>::Success(actor.sourceLevel.asset);
                });
        }
    }
#else
    (void)world;
    (void)roots;
#endif
    return Result<AssetId>::Success(AssetId{});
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
// 코드로 거부한다 — 여기서는 건너뛴다). Same이면 level에 그 Level을 쓴다(판정한 root가 없으면
// null).
RootLevels CheckRootLevels(World& world, Span<const ObjectHandle> roots,
                           ObjectHandle& level) noexcept {
    ObjectRegistry& objects = world.Objects();
    level = ObjectHandle{};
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

// 중첩 인스턴스 하나다(저장 순서 정렬용).
struct NestedEntry {
    PrefabInstanceId id;
    Guid instanceGuid;
};

bool NestedEntryLess(const NestedEntry& left, const NestedEntry& right) noexcept {
    return GuidLess(left.instanceGuid, right.instanceGuid);
}

// 저장 Level에서 세션 저장 입력(nested·variant)에 들지 않은 추적 인스턴스마다 Warning을 남긴다
// (Docs/Design/Prefab 15.29.15절 — 편집 World에 새로 놓은 prefab 인스턴스는 세션이 따라가지 않아
// 저장에서 빠진다, 세션 더하기는 PF6e3b·ST). level은 본문 루트의 Level(없으면 nested·variant
// 인스턴스의 Level)이다. 저장은 계속한다.
Result<void> WarnOutsideInstances(const PrefabSaveInput& input, ObjectHandle level,
                                  AssetId asset) noexcept {
    if (input.prefabs == nullptr) {
        return Result<void>::Success();
    }

    PrefabWorld& prefabs = *input.prefabs;
    const PrefabInstanceId first =
        input.variant.IsValid() ? input.variant
                                : (input.nested.IsEmpty() ? PrefabInstanceId{} : input.nested[0]);
    if (level.IsNull() && first.IsValid()) {
        if (const PrefabInstanceRecord* record = prefabs.FindInstance(first)) {
            level = record->level;
        }
    }

    if (level.IsNull()) {
        return Result<void>::Success();
    }

    Array<PrefabInstanceId> ids(prefabs.GetAllocator());
    if (auto listed = prefabs.CollectInstances(level, ids); !listed) {
        return listed;
    }

    for (const PrefabInstanceId id : ids) {
        bool inSession = id == input.variant;
        for (const PrefabInstanceId nested : input.nested) {
            inSession = inSession || id == nested;
        }

        const PrefabInstanceRecord* record = inSession ? nullptr : prefabs.FindInstance(id);
        if (record == nullptr) {
            continue;
        }

        Log::Warning(LogPrefabEditing,
                     "Prefab {Prefab} save skips prefab {Other} instance {Instance} in the edited "
                     "level; the editing session does not track it, so it is not saved",
                     asset.value, record->asset.value, record->instanceGuid);
    }

    return Result<void>::Success();
}

// 입력 모양을 보고 중첩 인스턴스를 instanceGuid 순으로 out에 담는다(15.29.3절 1). level은 roots의
// Level이다(null이면 중첩끼리 같아야 한다).
Result<void> CheckNestedInput(EditorPackageSet& set, World& world, const PrefabSaveInput& input,
                              ObjectHandle level, AssetId asset, Array<NestedEntry>& out,
                              AssetDiagnostic* failure) noexcept {
    if (input.nested.IsEmpty()) {
        return Result<void>::Success();
    }

    auto unsaveable = [&]() noexcept {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                    ErrorCode::InvalidArgument, asset);
    };
    if (input.prefabs == nullptr || &input.prefabs->GetWorld() != &world) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} save got nested instances without the prefab world of the "
                   "saved world",
                   asset.value);
        return unsaveable();
    }

    // 수집한 override 집합의 Name 토큰을 패키지 객체에 그대로 쓴다(같은 pool이어야 뜻이 같다).
    if (world.Objects().Names() != set.Registry().Names()) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} save needs the editing world and the package set to share one "
                   "name pool; nested override names would not read back",
                   asset.value);
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    asset);
    }

    if (!out.TryReserve(input.nested.Size())) {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                    asset);
    }

    ObjectHandle shared = level;
    for (const PrefabInstanceId id : input.nested) {
        if (!id.IsValid()) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} save got an untracked nested instance; nested prefabs are "
                       "tracked instances",
                       asset.value);
            return unsaveable();
        }

        const PrefabInstanceRecord* record = input.prefabs->FindInstance(id);
        if (record == nullptr) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} save got a stale nested instance id; the instance was "
                       "removed",
                       asset.value);
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::StaleHandle,
                                        asset);
        }

        if (!record->attachParent.IsNull()) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested instance {Instance} is attached to a parent; a "
                       "nested prefab placement cannot store an attachment",
                       asset.value, record->instanceGuid);
            return unsaveable();
        }

        if (shared.IsNull()) {
            shared = record->level;
        } else if (!(shared == record->level)) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested instance {Instance} belongs to another level than "
                       "the rest of the saved prefab",
                       asset.value, record->instanceGuid);
            return unsaveable();
        }

        (void)out.TryPushBack(NestedEntry{id, record->instanceGuid});
    }

    algo::Sort(out.View(), &NestedEntryLess);
    for (usize index = 1; index < out.Size(); ++index) {
        if (out[index - 1].id == out[index].id) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} save lists nested instance {Instance} twice", asset.value,
                       out[index].instanceGuid);
            return unsaveable();
        }
    }

    return Result<void>::Success();
}

// 중첩 인스턴스 수집의 주소 번호 하나다(15.29.3절 2 — 살아 있는 노드 handle → 수집 집합 주소 번호).
struct NestedNumber {
    // placements 번호다.
    uint32 instance = 0;
    // 수집 집합 주소 번호다(1부터 — addresses[number - 1]).
    uint32 number = 0;
    ObjectHandle handle;
};

bool NestedNumberLess(const NestedNumber& left, const NestedNumber& right) noexcept {
    return left.instance != right.instance ? left.instance < right.instance
                                           : left.number < right.number;
}

// 중첩 인스턴스를 instanceGuid 순으로 수집하고 주소 번호 대응을 numbers에 (인스턴스, 번호) 순으로
// 담는다(15.29.3절 2). 진단은 인스턴스마다 그 중첩 prefab 이름으로 Warning 로그를 남기고
// issueCount에 수를 더한다.
Result<void> CaptureNested(const PrefabSaveInput& input, Span<const NestedEntry> entries,
                           AssetId asset, Array<PrefabPlacement>& out, Array<NestedNumber>& numbers,
                           uint32& issueCount, AssetDiagnostic* failure) noexcept {
    if (!out.TryReserve(entries.Size())) {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                    asset);
    }

    Array<PrefabOverrideIssue> issues(out.GetAllocator());
    HashMap<ObjectHandle, uint32> map(out.GetAllocator());
    for (const NestedEntry& entry : entries) {
        // 입력 검사 뒤라 항목이 있다(fill이 World를 바꾸지 않는 계약 — 없어지면 낡은 id).
        const PrefabInstanceRecord* record = input.prefabs->FindInstance(entry.id);
        if (record == nullptr) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested instance {Instance} went away during the save",
                       asset.value, entry.instanceGuid);
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::StaleHandle,
                                        asset);
        }

        const AssetId nested = record->asset;
        PrefabPlacementCaptureInput capture;
        if (input.inputs.fill != nullptr) {
            if (auto filled = input.inputs.fill(entry.id, *record, capture, input.inputs.user);
                !filled) {
                return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, filled.Error(),
                                            asset);
            }
        }

        issues.Clear();
        capture.numbers = &map;
        PrefabPlacement placement(out.GetAllocator());
        auto captured =
            CapturePrefabPlacement(*input.prefabs, entry.id, capture, placement, &issues, failure);
        if (!issues.IsEmpty()) {
            LogPrefabOverrideIssues(nested, issues.View());
            issueCount += static_cast<uint32>(issues.Size());
        }

        if (!captured) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested instance {Instance} of {Nested} could not be "
                       "recorded: {Error}",
                       asset.value, entry.instanceGuid, nested.value,
                       ErrorCodeName(captured.Error()));
            return PrefabEditForward<void>(failure, captured.Error(), asset);
        }

        const uint32 instance = static_cast<uint32>(out.Size());
        if (!numbers.TryReserve(numbers.Size() + map.Count())) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                        asset);
        }

        map.ForEach([&numbers, instance](const ObjectHandle& handle, uint32 number) noexcept {
            (void)numbers.TryPushBack(NestedNumber{instance, number, handle});
        });
        (void)out.TryPushBack(Move(placement));
    }

    algo::Sort(numbers.View(), &NestedNumberLess);
    return Result<void>::Success();
}

// 중첩 인스턴스의 앵커 있는 root(원형 최상위 root·앵커 두고 뗀 root·중첩 집합의 추가 루트)가 그
// 배치로 구울 수 있는지 본다(15.29.3절 3 — World 편입 구움과 같은 판정). 편집 World에서 본문은
// 원점이라 이 곱은 펼친 원형의 그 root를 인스턴스 Transform 항등으로 구울 때의 곱과 같다.
Result<void> CheckNestedShear(World& world, Span<const PrefabPlacement> placements,
                              Span<const NestedNumber> numbers, AssetId asset,
                              AssetDiagnostic* failure) noexcept {
    ObjectRegistry& objects = world.Objects();
    for (const NestedNumber& entry : numbers) {
        // 앵커는 Actor root component에 있다. 추가 Actor는 그 Actor만 번호가 있으므로(선언
        // subobject는 추가 노드 기록 안이다) 번호 대응의 Actor에서 root를 찾는다.
        auto type = objects.AcquireType(world.Access(), entry.handle);
        if (!type) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, type.Error(), asset);
        }

        if (!type.Value().IsA(GeneratedType<Actor>::Id())) {
            continue;
        }

        auto root = world.With<Actor>(entry.handle,
                                      [](Actor& value) noexcept { return value.RootComponent(); });
        if (!root) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, root.Error(), asset);
        }

        if (root.Value().IsNull()) {
            continue;
        }

        const ObjectHandle component = root.Value();
        auto anchor = world.GetComponentAnchor(component);
        if (!anchor) {
            // 앵커 없는 root(부착된 root·앵커를 지운 root)다.
            if (anchor.Error() == ErrorCode::NotFound) {
                continue;
            }

            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, anchor.Error(), asset);
        }

        auto frame = world.GetComponentAnchorFrame(component);
        if (!frame) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, frame.Error(), asset);
        }

        Transform relative;
        {
            auto resolved = objects.Resolve<SceneComponent>(world.Access(), component);
            if (!resolved) {
                return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, resolved.Error(),
                                            asset);
            }

            auto pointer = resolved.Value().Get();
            if (!pointer) {
                return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, pointer.Error(),
                                            asset);
            }

            relative = pointer.Value()->RelativeTransform();
        }

        if (auto baked = BakeAnchoredRelative(relative, &frame.Value(), anchor.Value()); !baked) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested prefab {Nested} root is sheared by its placement; a "
                       "baked spawn could not place it",
                       asset.value, placements[entry.instance].prefab.asset.value);
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::PrefabTransformShear,
                                        ErrorCode::Unsupported, asset);
        }
    }

    return Result<void>::Success();
}

// 번호 있는 추가 Actor actor(NodeGuid node, 중첩 instance)의 선언 subobject 중 수집 번호가 없는
// 것을 표에 더한다(15.29.11절 — 펼치기가 그 subobject를 PrefabSubobjectNodeGuid(node, id) 노드로
// 만든다). subobject 이름은 소유 필드의 실효 이름(도구 이름, 없으면 C++ 이름)이다(수집·graph와 같은
// 판정).
Result<void> AddAddedSubobjectTargets(World& world, const TypeSchema& schema, ObjectHandle actor,
                                      const Guid& instance, const Guid& node,
                                      const HashSet<ObjectHandle>& numbered,
                                      PrefabNestedTargets& targets) noexcept {
    const ObjectRegistry& objects = world.Objects();
    for (const SubobjectSchema& declared : schema.subobjects) {
        const FieldSchema* field = nullptr;
        for (const FieldSchema& candidate : schema.fields) {
            if (candidate.id == declared.id) {
                field = &candidate;
                break;
            }
        }

        if (field == nullptr) {
            continue;
        }

        const Span<const char> name = field->toolName.IsEmpty() ? field->name : field->toolName;
        auto child = objects.FindChild(world.Access(), actor, StringView(name.Data(), name.Size()));
        if (!child) {
            if (child.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<void>::Failure(child.Error());
        }

        if (numbered.Contains(child.Value())) {
            continue;
        }

        const Guid path[] = {instance};
        if (auto added = targets.AddObject(child.Value(), Span<const Guid>(path, 1),
                                           PrefabSubobjectNodeGuid(node, declared.id));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 중첩 배치마다 펼친 Entity 경로 길이(틀 길이 — 비면 1 — + 그 원형의 가장 긴 Entity 경로)가
// MaxPrefabEntityPathDepth 이하인지 본다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O3).
// entries는 placements와 같은 순서다. 오류: 넘음 InvalidArgument·PrefabDepthExceeded(Error 로그).
Result<void> CheckNestedEntityDepth(const PrefabWorld& prefabs, Span<const NestedEntry> entries,
                                    Span<const PrefabPlacement> placements, AssetId asset,
                                    AssetDiagnostic* failure) noexcept {
    for (usize index = 0; index < placements.Size(); ++index) {
        const PrefabInstanceRecord* record = prefabs.FindInstance(entries[index].id);
        if (record == nullptr) {
            platform::Fatal("Prefab save: nested instance record went away while saving");
        }

        usize inner = 0;
        for (const PrefabArchetypePath& row : record->archetype->Paths()) {
            const usize length = row.entityPath.IsEmpty() ? row.path.Size() : row.entityPath.Size();
            inner = length > inner ? length : inner;
        }

        const PrefabPlacement& placement = placements[index];
        const usize frame = placement.entityFrame.IsEmpty() ? 1 : placement.entityFrame.Size();
        if (frame + inner > MaxPrefabEntityPathDepth) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested instance {Instance} would expand to an entity path "
                       "of {Length} instance ids, more than the entity path limit {Limit}",
                       asset.value, placement.instanceGuid, frame + inner,
                       MaxPrefabEntityPathDepth);
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::PrefabDepthExceeded,
                                        ErrorCode::InvalidArgument, asset);
        }
    }

    return Result<void>::Success();
}

// 수집 번호 대응으로 중첩 대상 표를 만든다(15.29.3절 4): handle → 번호 a → 수집 집합
// addresses[a - 1] → 표 주소 [N] + instancePath·node. Actor면 entityGuid 필드 값을 Entity 집합에
// 넣는다(spawn 다시 매기기 규칙의 값과 같아야 한다 — 다르면 계약 위반). entries는 placements와
// 같은 순서의 추적 항목이다(원형 노드 Entity는 원형 Entity 경로를 따른다 — Docs/Design/Prefab/
// 24-Pf7e3OneLevel.ko.md 16.33.3절).
Result<void> BuildNestedTargets(Allocator& allocator, World& world, const PrefabWorld& prefabs,
                                Span<const NestedEntry> entries,
                                Span<const PrefabPlacement> placements,
                                Span<const NestedNumber> numbers, AssetId asset,
                                PrefabNestedTargets& targets, AssetDiagnostic* failure) noexcept {
    ObjectRegistry& objects = world.Objects();
    // 번호 있는 객체 전부다(추가 Actor의 선언 subobject 중 수집이 따로 번호를 준 것은 그 번호로
    // 표에 들어간다).
    HashSet<ObjectHandle> numbered(allocator);
    for (const NestedNumber& entry : numbers) {
        if (!numbered.Add(entry.handle)) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                        asset);
        }
    }

    Array<Guid> path(allocator);
    for (const NestedNumber& entry : numbers) {
        const PrefabPlacement& placement = placements[entry.instance];
        const Span<const PrefabNodeAddress> addresses = placement.overrides.addresses.View();
        if (entry.number == 0 || entry.number > addresses.Size()) {
            platform::Fatal("Prefab save: nested collect number outside its address table");
        }

        const PrefabNodeAddress& address = addresses[entry.number - 1];
        path.Clear();
        if (!path.TryPushBack(placement.instanceGuid) ||
            !path.TryAppend(address.instancePath.View())) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                        asset);
        }

        if (auto added = targets.AddObject(entry.handle, path.View(), address.node); !added) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, added.Error(), asset);
        }

        auto type = objects.AcquireType(world.Access(), entry.handle);
        if (!type) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, type.Error(), asset);
        }

        if (!type.Value().IsA(GeneratedType<Actor>::Id())) {
            continue;
        }

        Guid entity{};
        {
            auto resolved = objects.Resolve<Actor>(world.Access(), entry.handle);
            if (!resolved) {
                return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, resolved.Error(),
                                            asset);
            }

            auto pointer = resolved.Value().Get();
            if (!pointer) {
                return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, pointer.Error(),
                                            asset);
            }

            entity = pointer.Value()->GetEntityGuid();
        }

        // 다시 열면 그 Actor가 갖는 Entity다. 원형 노드는 spawn이 이미 이 값을 주었다(다르면 spawn
        // 다시 매기기 계약 위반). 세션에서 새로 더한 추가 Actor는 아직 지금 entityGuid라 그 값을
        // 가리키는 본문 SoftEntityId는 표 밖으로 거부된다(본문 값을 바꾸지 않는다 — 15.29.9절).
        const uint32 archetypeNodes = placement.overrides.archetypeNodes;
        Guid local = address.node;
        if (entry.number <= archetypeNodes) {
            // 수집 주소는 원형에서 온다(찾지 못하면 계약 위반).
            const PrefabInstanceRecord* record = prefabs.FindInstance(entries[entry.instance].id);
            if (record == nullptr) {
                platform::Fatal("Prefab save: nested instance record went away while saving");
            }

            auto node = record->archetype->FindNode(address);
            if (!node) {
                platform::Fatal("Prefab save: nested collect address is not in its archetype");
            }

            local = record->archetype->NodeEntity(node.Value());
        }

        const Guid expected =
            PrefabInstanceEntity(placement.instanceGuid, placement.entityFrame.View(), local);
        if (!(entity == expected) && entry.number <= archetypeNodes) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} nested instance {Instance} actor has entity {Entity}, "
                       "which differs from its address entity {Expected}",
                       asset.value, placement.instanceGuid, entity, expected);
            platform::Fatal("Prefab save: nested actor entity breaks the spawn renumbering rule");
        }

        if (auto added = targets.AddEntity(expected); !added) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, added.Error(), asset);
        }

        if (entry.number > archetypeNodes) {
            if (auto declared = AddAddedSubobjectTargets(world, type.Value().Schema(), entry.handle,
                                                         placement.instanceGuid, address.node,
                                                         numbered, targets);
                !declared) {
                return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, declared.Error(),
                                            asset);
            }
        }
    }

    return Result<void>::Success();
}

// 의존 쓰임 표에 구성 대상 prefab(경로 없는 대표 값)을 plain·Required 쓰임으로 더한다(같은 값이
// 있으면 그 쓰임에 표지만 더한다 — 15.29.3절 8).
Result<void> AddCompositionUse(Array<WorldBodySoftUse>& uses, AssetId prefab) noexcept {
    for (WorldBodySoftUse& use : uses) {
        if (use.value.asset == prefab && use.value.objectPath.ByteCount() == 0) {
            use.plain = true;
            use.required = true;
            return Result<void>::Success();
        }
    }

    WorldBodySoftUse use(uses.GetAllocator());
    if (auto assigned = use.value.TryAssign(prefab, StringView()); !assigned) {
        return assigned;
    }

    use.plain = true;
    use.required = true;
    return uses.TryPushBack(Move(use));
}

// 본문 값과 override payload(인코딩이 보지 못한다)가 고른 클래스를 out에 모은다(TypeId 순·중복
// 없음 — Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절). 오류: payload 손상, 할당 실패.
Result<void> CollectClassTypes(TypeRegistry& types, const PrefabBodyEncodeResult& encoded,
                               const PrefabCompositionView& composition,
                               Array<TypeId>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<Guid> values(allocator);
    if (composition.overrides != nullptr) {
        if (auto collected = CollectPrefabOverrideGuids(allocator, *composition.overrides, values);
            !collected) {
            return collected;
        }
    }

    for (const PrefabPlacement& placement : composition.nested) {
        if (auto collected = CollectPrefabOverrideGuids(allocator, placement.overrides, values);
            !collected) {
            return collected;
        }
    }

    if (auto added = out.TryAppend(encoded.classUses.View()); !added) {
        return added;
    }

    return AddRegisteredClasses(types, values, out);
}

// 본문 쓰임과 구성 쓰임(중첩 prefab, 중첩 override의 추가 중첩 prefab, 기준)을 out에 담는다.
Result<void> CollectUses(TypeRegistry& types, Span<const WorldBodySoftUse> body,
                         const PrefabCompositionView& composition,
                         Array<WorldBodySoftUse>& out) noexcept {
    if (!out.TryReserve(body.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const WorldBodySoftUse& use : body) {
        WorldBodySoftUse copy(out.GetAllocator());
        if (auto assigned = copy.value.TryAssign(use.value); !assigned) {
            return assigned;
        }

        copy.plain = use.plain;
        copy.lazy = use.lazy;
        copy.editorOnly = use.editorOnly;
        copy.required = use.required;
        (void)out.TryPushBack(Move(copy));
    }

    // override payload byte 안 Soft 쓰임(인코딩이 보지 못한다)을 합친다(Docs/Design/Prefab/
    // 28-Pf7gOverrideMigration.ko.md 16.36.3절 N5). out은 아직 본문 쓰임뿐이라 정렬이다.
    if (composition.overrides != nullptr) {
        if (auto collected = prefab_editor_detail::CollectPrefabOverrideSoftUses(
                out.GetAllocator(), types, *composition.overrides, out);
            !collected) {
            return collected;
        }
    }

    for (const PrefabPlacement& placement : composition.nested) {
        if (auto collected = prefab_editor_detail::CollectPrefabOverrideSoftUses(
                out.GetAllocator(), types, placement.overrides, out);
            !collected) {
            return collected;
        }
    }

    auto addSet = [&](const PrefabOverrideSet& set) noexcept -> Result<void> {
        for (const PrefabAddedNode& node : set.added) {
            if (node.kind != PrefabAddedNodeKind::NestedInstance) {
                continue;
            }

            if (auto added = AddCompositionUse(out, node.prefab.asset); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    if (!composition.base.IsNull()) {
        if (auto added = AddCompositionUse(out, composition.base); !added) {
            return added;
        }
    }

    if (composition.overrides != nullptr) {
        if (auto added = addSet(*composition.overrides); !added) {
            return added;
        }
    }

    for (const PrefabPlacement& placement : composition.nested) {
        if (auto added = AddCompositionUse(out, placement.prefab.asset); !added) {
            return added;
        }

        if (auto added = addSet(placement.overrides); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// variant 저장의 입력 모양을 보고 variant 편집 인스턴스를 수집해 out에 담고 base에 그 원형 에셋을
// 쓴다(15.29.10절 PF6e2b — out.overrides가 저장할 집합). 진단은 기준 prefab 이름으로 Warning 로그를
// 남기고 issueCount에 더한다.
Result<void> CaptureVariant(EditorPackageSet& set, World& world, const PrefabSaveInput& input,
                            AssetId asset, PrefabPlacement& out, AssetId& base, uint32& issueCount,
                            AssetDiagnostic* failure) noexcept {
    auto unsaveable = [&]() noexcept {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                    ErrorCode::InvalidArgument, asset);
    };
    if (!input.roots.IsEmpty() || !input.nested.IsEmpty()) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} variant save got root actors or nested instances; a variant "
                   "stores only its base and overrides",
                   asset.value);
        return unsaveable();
    }

    if (input.prefabs == nullptr || &input.prefabs->GetWorld() != &world) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} variant save got no prefab world of the saved world",
                   asset.value);
        return unsaveable();
    }

    // 수집한 override 집합의 Name 토큰을 패키지 객체에 그대로 쓴다(같은 pool이어야 뜻이 같다).
    if (world.Objects().Names() != set.Registry().Names()) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} save needs the editing world and the package set to share one "
                   "name pool; variant override names would not read back",
                   asset.value);
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    asset);
    }

    const PrefabInstanceRecord* record = input.prefabs->FindInstance(input.variant);
    if (record == nullptr) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} variant save got a stale instance id; the instance was removed",
                   asset.value);
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::StaleHandle,
                                    asset);
    }

    if (!record->attachParent.IsNull()) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} variant instance {Instance} is attached to a parent; a variant "
                   "cannot store an attachment",
                   asset.value, record->instanceGuid);
        return unsaveable();
    }

    // variant 편집 인스턴스만 받는다(다른 인스턴스의 수집은 그 인스턴스 Entity frame이라 다시 열면
    // 맞지 않는다 — 열기가 같은 열쇠로 펼친다).
    if (!(record->instanceGuid == PrefabVariantEditGuid(asset))) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} variant save got instance {Instance}, which is not the variant "
                   "editing instance of this prefab",
                   asset.value, record->instanceGuid);
        return unsaveable();
    }

    // variant는 원점을 담지 않는다 — 인스턴스를 옮겼으면 그 이동은 저장되지 않는다(root relative
    // 편집은 override로 저장된다).
    const Transform identity = Transform::Identity();
    if (!(record->transform.rotation == identity.rotation) ||
        !(record->transform.translation == identity.translation) ||
        !(record->transform.scale == identity.scale)) {
        Log::Warning(LogPrefabEditing,
                     "Prefab {Prefab} variant instance {Instance} was moved; a variant stores no "
                     "origin and the move is not saved",
                     asset.value, record->instanceGuid);
    }

    base = record->asset;
    PrefabPlacementCaptureInput capture;
    if (input.inputs.fill != nullptr) {
        if (auto filled = input.inputs.fill(input.variant, *record, capture, input.inputs.user);
            !filled) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, filled.Error(), asset);
        }
    }

    Array<PrefabOverrideIssue> issues(out.overrides.addresses.GetAllocator());
    HashMap<ObjectHandle, uint32> numbers(out.overrides.addresses.GetAllocator());
    capture.numbers = &numbers;
    auto captured =
        CapturePrefabPlacement(*input.prefabs, input.variant, capture, out, &issues, failure);
    if (!issues.IsEmpty()) {
        LogPrefabOverrideIssues(base, issues.View());
        issueCount += static_cast<uint32>(issues.Size());
    }

    if (!captured) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} variant instance of {Base} could not be recorded: {Error}",
                   asset.value, base.value, ErrorCodeName(captured.Error()));
        return PrefabEditForward<void>(failure, captured.Error(), asset);
    }

    return RefusePrefabInstanceNativeEditData(world, numbers, asset, failure);
}

// 두 별칭의 대상 주소(to, toPath)가 같은지다.
bool SameSaveAliasTarget(const PrefabNodeAlias& left, const PrefabNodeAlias& right) noexcept {
    return left.to == right.to && SamePrefabInstancePath(left.toPath.View(), right.toPath.View());
}

// 저장할 주소 별칭을 out에 만든다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 저장,
// 25-Pf7e3c2Session.ko.md 16.33.16절 S12): aliases(세션 별칭 — 덧붙이기 순)에서 본문 대상
// 별칭(toPath 빔)은 대상이 이번 본문 nodeInfo에 없으면 버리고(풀린 노드를 뒤에 지운 경우 — 옛
// 주소는 고아가 맞다, 본문이 없으면 모두 버린다), 대상 경로 별칭은 toPath[0]이 이번 중첩 배치
// placements의 instanceGuid가 아니면 버린다(그 중첩을 지웠다). (from 경로, from 노드) 순으로
// 정렬하며 같은 from·같은 대상(to, toPath)은 하나로 줄인다. 오류(Error 로그): variant 저장에
// 별칭, from 경로가 비거나 한도보다 길거나 원소 0, from·to 노드 0, 대상 경로가 한도 이상이거나
// 원소 0, 같은 from 주소 Entity 열쇠에 다른 대상(다음 해석이 거부할 저장물 — 세션 풀기가 미리
// 거부하는 계약 위반) InvalidArgument, 별칭 수가 MaxPrefabNodeAliases보다 많음
// CapacityExceeded, 할당 실패.
Result<void> BuildSaveAliases(Span<const PrefabNodeAlias> aliases,
                              Span<const PrefabNodeInfo> nodeInfo,
                              Span<const PrefabPlacement> placements, bool variant, bool hasBody,
                              AssetId asset, Array<PrefabNodeAlias>& out,
                              AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (aliases.IsEmpty()) {
        return Result<void>::Success();
    }

    auto refuse = [&](const char* reason) noexcept {
        Log::Error(LogPrefabEditing, "Prefab {Prefab} save got invalid node aliases: {Reason}",
                   asset.value, StringView(reason));
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    asset);
    };
    // variant 세션은 Nested()가 비어 세션 별칭이 생기지 않는다(계약 위반만 온다).
    if (variant) {
        return refuse("a variant cannot hold aliases");
    }

    Allocator& allocator = out.GetAllocator();
    HashSet<Guid> body(allocator);
    if (!body.Reserve(nodeInfo.Size()) || !out.TryReserve(aliases.Size())) {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                    asset);
    }

    for (const PrefabNodeInfo& info : nodeInfo) {
        (void)body.Add(info.node);
    }

    for (const PrefabNodeAlias& alias : aliases) {
        if (alias.from.instancePath.IsEmpty() ||
            alias.from.instancePath.Size() > MaxPrefabNestingDepth) {
            return refuse("an alias source path is empty or too deep");
        }

        for (const Guid& step : alias.from.instancePath) {
            if (step == Guid{}) {
                return refuse("an alias source path holds an empty instance id");
            }
        }

        if (alias.from.node == Guid{} || alias.to == Guid{}) {
            return refuse("an alias has an empty node");
        }

        if (alias.toPath.Size() >= MaxPrefabNestingDepth) {
            return refuse("an alias target path is too deep");
        }

        for (const Guid& step : alias.toPath) {
            if (step == Guid{}) {
                return refuse("an alias target path holds an empty instance id");
            }
        }

        if (alias.toPath.IsEmpty()) {
            if (!hasBody || !body.Contains(alias.to)) {
                continue;
            }
        } else {
            bool placed = false;
            for (const PrefabPlacement& placement : placements) {
                placed = placed || placement.instanceGuid == alias.toPath[0];
            }

            if (!placed) {
                continue;
            }
        }

        if (auto copied = AppendCopy(alias, out); !copied) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, copied.Error(), asset);
        }
    }

    algo::Sort(out.View(), &PrefabNodeAliasLess);
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept != 0 && !PrefabNodeAliasLess(out[kept - 1], out[index])) {
            if (!SameSaveAliasTarget(out[kept - 1], out[index])) {
                return refuse("one alias source has two targets");
            }

            continue;
        }

        if (kept != index) {
            out[kept] = Move(out[index]);
        }

        ++kept;
    }

    while (out.Size() > kept) {
        (void)out.TryPopBack();
    }

    // 주소 Entity는 합성이라 from이 달라도 열쇠가 같을 수 있다 — 한 열쇠는 한 대상이어야 다음
    // 해석(FinishPrefabArchetype)이 받는다.
    HashMap<Guid, uint32> targets(allocator);
    if (!targets.Reserve(out.Size())) {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                    asset);
    }

    for (usize index = 0; index < out.Size(); ++index) {
        const PrefabNodeAlias& alias = out[index];
        const Guid key = DerivePrefabAddressEntity(alias.from.instancePath.View(), alias.from.node);
        if (const uint32* target = targets.Find(key)) {
            if (!SameSaveAliasTarget(out[*target], alias)) {
                return refuse("two alias sources with one address entity have two targets");
            }

            continue;
        }

        (void)targets.Insert(key, static_cast<uint32>(index));
    }

    if (out.Size() > MaxPrefabNodeAliases) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} save has {Count} node aliases, more than the limit {Limit}",
                   asset.value, out.Size(), MaxPrefabNodeAliases);
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                    asset);
    }

    return Result<void>::Success();
}

// 저장할 접두 별칭을 out에 만든다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12·16.33.13절
// 저장): aliases(세션 별칭 — 덧붙이기 순)를 from 순으로 정렬하고 같은 from·같은 to는 하나로 줄인다.
// from 머리가 이번 중첩 배치이면 버린다(그 주소는 살아 있는 중첩의 주소다 — Warning 로그). 그다음
// 사슬이 이어지는 별칭만 남긴다: to가 이번 중첩 배치 placements이거나, 남는 노드 별칭 nodeAliases의
// from 머리이거나, 남긴 다른 접두 별칭의 from 머리다(M'을 뒤에 완전히 풀었으면 노드 별칭으로, 한 층
// 풀었으면 다음 접두 별칭으로 이어진다). 이어지지 않는 별칭은 버린다(M'을 지움 — 옛 주소는 고아가
// 맞다).
// 오류(Error 로그): variant 저장에 별칭, from 길이가 2..MaxPrefabNestingDepth가 아님·원소 0·to 0,
// 같은 from에 다른 to InvalidArgument, 별칭 수가 MaxPrefabPathAliases보다 많음 CapacityExceeded,
// 할당 실패.
Result<void> BuildSavePathAliases(Span<const PrefabPathAlias> aliases,
                                  Span<const PrefabPlacement> placements,
                                  Span<const PrefabNodeAlias> nodeAliases, bool variant,
                                  AssetId asset, Array<PrefabPathAlias>& out,
                                  AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (aliases.IsEmpty()) {
        return Result<void>::Success();
    }

    auto refuse = [&](const char* reason) noexcept {
        Log::Error(LogPrefabEditing, "Prefab {Prefab} save got invalid path aliases: {Reason}",
                   asset.value, StringView(reason));
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                    asset);
    };
    auto outOfMemory = [&]() noexcept {
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                    asset);
    };
    if (variant) {
        return refuse("a variant cannot hold path aliases");
    }

    Allocator& allocator = out.GetAllocator();
    HashSet<Guid> nested(allocator);
    Array<PrefabPathAlias> sorted(allocator);
    if (!nested.Reserve(placements.Size()) || !sorted.TryReserve(aliases.Size())) {
        return outOfMemory();
    }

    for (const PrefabPlacement& placement : placements) {
        (void)nested.Add(placement.instanceGuid);
    }

    for (const PrefabPathAlias& alias : aliases) {
        if (alias.from.Size() < 2 || alias.from.Size() > MaxPrefabNestingDepth) {
            return refuse("a path alias source is shorter than 2 or too deep");
        }

        for (const Guid& step : alias.from) {
            if (step == Guid{}) {
                return refuse("a path alias source holds an empty instance id");
            }
        }

        if (alias.to == Guid{}) {
            return refuse("a path alias has an empty target");
        }

        if (nested.Contains(alias.from[0])) {
            Log::Warning(LogPrefabEditing,
                         "Prefab {Prefab} save drops a path alias whose source starts at nested "
                         "instance {Instance}, which is placed again",
                         asset.value, alias.from[0]);
            continue;
        }

        if (auto copied = AppendCopy(alias, sorted); !copied) {
            return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, copied.Error(), asset);
        }
    }

    algo::Sort(sorted.View(), &PrefabPathAliasLess);
    usize unique = 0;
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (unique != 0 && !PrefabPathAliasLess(sorted[unique - 1], sorted[index])) {
            if (!(sorted[unique - 1].to == sorted[index].to)) {
                return refuse("one path alias source has two targets");
            }

            continue;
        }

        if (unique != index) {
            sorted[unique] = Move(sorted[index]);
        }

        ++unique;
    }

    while (sorted.Size() > unique) {
        (void)sorted.TryPopBack();
    }

    // 이어지는 머리다: 중첩 배치, 노드 별칭 from 머리, 남긴 접두 별칭 from 머리(남길 것이 없을
    // 때까지 돈다 — 바퀴마다 하나 이상 남기므로 많아야 별칭 수만큼).
    HashSet<Guid> reach(allocator);
    Array<uint8> kept(allocator);
    if (!reach.Reserve(placements.Size() + nodeAliases.Size() + sorted.Size()) ||
        !kept.TryResize(sorted.Size())) {
        return outOfMemory();
    }

    for (const PrefabPlacement& placement : placements) {
        (void)reach.Add(placement.instanceGuid);
    }

    for (const PrefabNodeAlias& alias : nodeAliases) {
        if (!alias.from.instancePath.IsEmpty()) {
            (void)reach.Add(alias.from.instancePath[0]);
        }
    }

    usize count = 0;
    for (bool changed = true; changed;) {
        changed = false;
        for (usize index = 0; index < sorted.Size(); ++index) {
            if (kept[index] == 0 && reach.Contains(sorted[index].to)) {
                kept[index] = 1;
                ++count;
                changed = true;
                (void)reach.Add(sorted[index].from[0]);
            }
        }
    }

    if (count > MaxPrefabPathAliases) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} save has {Count} path aliases, more than the limit {Limit}",
                   asset.value, count, MaxPrefabPathAliases);
        return PrefabEditFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::CapacityExceeded,
                                    asset);
    }

    if (!out.TryReserve(count)) {
        return outOfMemory();
    }

    for (usize index = 0; index < sorted.Size(); ++index) {
        if (kept[index] != 0) {
            (void)out.TryPushBack(Move(sorted[index]));
        }
    }

    return Result<void>::Success();
}

// 중첩 배치의 자리를 pivot 기준으로 바꾼다. 수집이 적은 자리는 레벨 좌표라, 본문과 같은 World
// 좌표의 기록에서 다시 구한다. entries는 placements와 같은 순서다.
void PlaceNestedInSpace(const PrefabWorld& prefabs, Span<const NestedEntry> entries,
                        const Vec3d& pivot, Array<PrefabPlacement>& placements) noexcept {
    for (usize index = 0; index < placements.Size(); ++index) {
        const PrefabInstanceRecord* record = prefabs.FindInstance(entries[index].id);
        if (record == nullptr) {
            platform::Fatal("Prefab save: nested instance record went away while saving");
        }

        placements[index].transform = record->transform;
        placements[index].transform.translation = record->transform.translation - pivot;
    }
}

// 부착 부모가 중첩 인스턴스의 객체인지다. 그런 부착은 저장할 수 없으므로 떼지 않고 인코딩이
// 거부하게 한다.
bool IsNestedObject(ObjectHandle parent, void* user) noexcept {
    return static_cast<const PrefabNestedTargets*>(user)->Find(parent) != nullptr;
}

// 저장한 객체와 주소를 out에 담는다.
Result<void> ListSavedNodes(const PrefabBodyEncodeResult& encoded,
                            const PrefabNestedTargets& targets,
                            Array<PrefabSavedNode>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    if (auto reserved = out.TryReserve(encoded.nodes.Size() + targets.Count()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < encoded.nodes.Size(); ++index) {
        PrefabSavedNode saved(allocator);
        saved.object = encoded.nodes[index];
        saved.address.node = encoded.nodeInfo[index].node;
        (void)out.TryPushBack(Move(saved));
    }

    bool copied = true;
    targets.ForEach([&](ObjectHandle object, const PrefabNodeAddress& address) noexcept {
        PrefabSavedNode saved(allocator);
        saved.object = object;
        saved.address.node = address.node;
        copied = copied && saved.address.instancePath.TryAppend(address.instancePath.View()).IsOk();
        (void)out.TryPushBack(Move(saved));
    });
    return copied ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// lock이 null이면 디스크에 저장하지 않는다.
Result<PrefabSaveResult> SavePrefabImpl(Allocator& allocator, EditorPackageSet& set,
                                        const AssetDatabaseLock* lock, World& world,
                                        const PrefabSaveInput& input, AssetId asset,
                                        AssetDiagnostic* failure) noexcept {
    using Out = PrefabSaveResult;
    if (set.Index() == nullptr || set.Hooks() == nullptr || asset.IsNull()) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                   asset);
    }

    // 형이 바뀐 값을 클래스 기본값으로 읽은 세션은 어느 asset에도 쓰지 않는다(Docs/Design/Prefab
    // 16.41절 H8 — 패키지를 열기 전에 본다. 다른 asset에 저장해도 옛 값이 기본값으로 바뀐다).
    if (input.retypedFields != 0) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} cannot be saved from a session that opened {Retyped} stored "
                   "field values with a changed type",
                   asset.value, input.retypedFields);
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::NewerVersion,
                                   ErrorCode::Unsupported, asset);
    }

    if (input.space && input.variant.IsValid()) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} is a variant; a variant stores no origin, so it cannot be "
                   "saved around a pivot",
                   asset.value);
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

    // variant 수집(15.29.10절 PF6e2b): roots·nested가 비므로 아래 본문·중첩 단계는 아무 일도 하지
    // 않고, 모양·걷기·의존·revision·칸 쓰기가 base·overrides를 받는다.
    PrefabPlacement variant(allocator);
    AssetId base{};
    uint32 issueCount = 0;
    if (input.variant.IsValid()) {
        if (auto captured =
                CaptureVariant(set, world, input, asset, variant, base, issueCount, failure);
            !captured) {
            return Result<Out>::Failure(captured.Error());
        }
    } else if (input.roots.IsEmpty() && input.nested.IsEmpty()) {
        Log::Error(LogPrefabEditing,
                   "Prefab {Prefab} save got neither root actors nor nested instances",
                   asset.value);
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                   asset);
    }

    ObjectHandle level{};
    if (const RootLevels levels = CheckRootLevels(world, input.roots, level);
        levels != RootLevels::Same) {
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

    Array<NestedEntry> entries(allocator);
    if (auto checked = CheckNestedInput(set, world, input, level, asset, entries, failure);
        !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    // 중첩 수집(15.29.3절 2 — 진단은 Warning 로그와 결과 수).
    Array<PrefabPlacement> placements(allocator);
    Array<NestedNumber> numbers(allocator);
    if (auto captured =
            CaptureNested(input, entries.View(), asset, placements, numbers, issueCount, failure);
        !captured) {
        return Result<Out>::Failure(captured.Error());
    }

    if (input.space && !entries.IsEmpty()) {
        PlaceNestedInSpace(*input.prefabs, entries.View(), input.space.Value().pivot, placements);
    }

    // Entity 경로 한도(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O3 — 만드는 쪽이
    // 거부한다): 중첩 배치 틀(없으면 [N]) ++ 그 원형의 가장 긴 Entity 경로.
    if (auto checked = CheckNestedEntityDepth(*input.prefabs, entries.View(), placements.View(),
                                              asset, failure);
        !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    // 중첩 인스턴스 안의 native 편집 데이터도 바깥 prefab에 남지 않는다.
    Array<ObjectHandle> nestedObjects(allocator);
    if (auto reserved = nestedObjects.TryReserve(numbers.Size()); !reserved) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, reserved.Error(), asset);
    }

    for (const NestedNumber& number : numbers) {
        (void)nestedObjects.TryPushBack(number.handle);
    }

    if (auto checked = RefusePrefabNativeEditData(world, nestedObjects.View(), asset, failure);
        !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    // shear 검사(15.29.3절 3).
    if (auto sheared = CheckNestedShear(world, placements.View(), numbers.View(), asset, failure);
        !sheared) {
        return Result<Out>::Failure(sheared.Error());
    }

    // 중첩 대상 표(15.29.3절 4 — 본문 → 중첩 참조 행과 본문 SoftEntityId 허용 집합).
    PrefabNestedTargets targets(allocator);
    if (auto built = BuildNestedTargets(allocator, world, *input.prefabs, entries.View(),
                                        placements.View(), numbers.View(), asset, targets, failure);
        !built) {
        return Result<Out>::Failure(built.Error());
    }

    // 본문 root가 중첩 인스턴스의 노드(원형 Actor·세션 추가 Actor)면 같은 Actor가 본문과 중첩에
    // 이중으로 저장된다(원형 Actor면 펼친 원형에서 주소 Entity가 겹쳐 해석이 실패한다
    // — 15.29.11절). World Actor의 Inner는 소유 Actor를 따르므로 root만 본다.
    for (const ObjectHandle root : input.roots) {
        if (targets.Find(root) != nullptr) {
            Log::Error(LogPrefabEditing,
                       "Prefab {Prefab} root actor also belongs to a nested prefab instance; a "
                       "body actor cannot be a node of a nested instance",
                       asset.value);
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::PrefabUnsaveableNode,
                                       ErrorCode::InvalidArgument, asset);
        }
    }

    const PrefabNestedTargets* nestedTargets = targets.IsEmpty() ? nullptr : &targets;
    TypeRegistry& types = world.Objects().Types();
    const bool hasBody = !input.roots.IsEmpty();
    PrefabBodyEncodeResult encoded(allocator);
    // 본문을 읽는 동안만 root의 자리를 새 원점 기준으로 둔다. revision을 세는 두 번째 인코딩까지
    // 이어지고, 중간에 실패하면 소멸이 되돌린다.
    RootTransformSaveSwap space(allocator);
    if (hasBody && input.space) {
        if (auto begun = space.Begin(world, input.roots, input.space.Value().pivot,
                                     RootAttachmentFilter{&IsNestedObject, &targets});
            !begun) {
            return PrefabEditFail<Out>(failure,
                                       begun.Error() == ErrorCode::Unsupported
                                           ? AssetDiagnosticCode::PrefabTransformShear
                                           : AssetDiagnosticCode::None,
                                       begun.Error(), asset);
        }
    }

    if (hasBody) {
        if (auto made =
                EncodePrefabBody(allocator, world.Objects(), types, world.Access(), input.roots,
                                 input.guids, encoded, failure, {}, nestedTargets);
            !made) {
            return PrefabEditForward<Out>(failure, made.Error(), asset);
        }

        if (auto checked = RefusePrefabActorsNativeEditData(world, input.roots, asset, failure);
            !checked) {
            return Result<Out>::Failure(checked.Error());
        }

        if (auto checked = ValidatePrefabNodeInfo(allocator, encoded.bytes.View(),
                                                  encoded.nodeInfo.View(), failure);
            !checked) {
            Log::Error(LogPrefabEditing, "Prefab {Prefab} node information does not match its body",
                       asset.value);
            return PrefabEditForward<Out>(failure, checked.Error(), asset);
        }
    }

    // 모양 규칙(15.29.3절 6 — 저장할 새 칸).
    const bool isVariant = !base.IsNull();
    const PrefabOverrideSet* overrides = isVariant ? &variant.overrides : nullptr;
    PrefabCompositionShape shape;
    shape.base = base;
    shape.baseSet = isVariant;
    shape.overrides = overrides;
    shape.nested = placements.View();
    shape.crossReferences = encoded.crossReferences.View();
    shape.objectCount = encoded.description.objectCount;
    shape.bodyEmpty = !hasBody;
    shape.nodeInfo = encoded.nodeInfo.View();
    shape.bodyTypes = encoded.description.types.Size();
    shape.bodySubobjects = encoded.description.subobjects.Size();
    if (auto valid =
            ValidatePrefabComposition(allocator, shape, PrefabOverrideSource::Caller, failure);
        !valid) {
        Log::Error(
            LogPrefabEditing,
            "Prefab {Prefab} composition (base, overrides, nested placements) breaks the "
            "composition rules ({Code})",
            asset.value,
            AssetDiagnosticName(failure != nullptr ? failure->code : AssetDiagnosticCode::None));
        return PrefabEditForward<Out>(failure, valid.Error(), asset);
    }

    // 주소 별칭(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 저장 — 세션 풀기가 준다).
    Array<PrefabNodeAlias> aliases(allocator);
    if (auto built = BuildSaveAliases(input.aliases, encoded.nodeInfo.View(), placements.View(),
                                      isVariant, hasBody, asset, aliases, failure);
        !built) {
        return Result<Out>::Failure(built.Error());
    }

    // 접두 별칭(24-Pf7e3OneLevel 16.33.12절 저장 — 세션 한 층 풀기가 준다).
    Array<PrefabPathAlias> pathAliases(allocator);
    if (auto built = BuildSavePathAliases(input.pathAliases, placements.View(), aliases.View(),
                                          isVariant, asset, pathAliases, failure);
        !built) {
        return Result<Out>::Failure(built.Error());
    }

    // 순환·깊이·노드 수(15.29.3절 7 — 머리 걷기, 패키지 그대로).
    const PrefabCompositionView composition{
        base,           overrides,         placements.View(), encoded.crossReferences.View(),
        aliases.View(), pathAliases.View()};
    if (!placements.IsEmpty() || isVariant) {
        // 편집기 공급 묶음이 캐시 칸을 요구해 두는 빈 캐시다(머리 걷기는 with만 부르고 자기 지역
        // 캐시를 쓴다 — 여기 남는 메모는 없다).
        PrefabArchetypeCache scratch(allocator);
        PrefabEditorArchetypes source{&set, &scratch, &types, &allocator};
        PrefabChainRoot root;
        root.asset = asset;
        root.objectCount = encoded.description.objectCount;
        root.bodyTypes = encoded.description.types.View();
        root.bodySubobjects = encoded.description.subobjects.View();
        root.base = base;
        root.overrides = overrides;
        root.nested = placements.View();
        if (auto walked =
                CheckPrefabResolveChain(MakeEditorPrefabResolveSources(source), allocator, types,
                                        ClassDefaultsConfiguration::Editor, root, failure);
            !walked) {
            // 뿌리를 지나는 순환(다시 만난 prefab = 저장할 prefab)은 저장할 칸이 만든 호출자 입력
            // 오류다. 뿌리와 무관한 순환(디스크의 B ⊃ C ⊃ B)은 패키지 손상 그대로 CorruptData다.
            if (walked.Error() == ErrorCode::CorruptData && failure != nullptr &&
                failure->code == AssetDiagnosticCode::PrefabCycle && failure->related == asset) {
                failure->error = ErrorCode::InvalidArgument;
                return Result<Out>::Failure(ErrorCode::InvalidArgument);
            }

            return PrefabEditForward<Out>(failure, walked.Error(), asset);
        }
    }

    // 의존 표(11.4절 — 공용 분류, 자기 자신은 None, 구성 대상은 Hard).
    Array<WorldBodySoftUse> uses(allocator);
    if (auto collected = CollectUses(types, encoded.softUses.View(), composition, uses);
        !collected) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, collected.Error(), asset);
    }

    WorldBodyDependencies dependencies(allocator);
    if (auto classified = ClassifyWorldBodyDependencies(
            allocator, set, asset, uses.View(), PrefabReferenceRules(asset), dependencies, failure);
        !classified) {
        return PrefabEditForward<Out>(failure, classified.Error(), asset);
    }

    Array<TypeId> classTypes(allocator);
    if (auto collected = CollectClassTypes(types, encoded, composition, classTypes); !collected) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, collected.Error(), asset);
    }

    LevelNodeTagSink recordTags(allocator);
    if (auto collected = CollectRecordTags(allocator, *set.Hooks(), encoded.bytes.View(), overrides,
                                           placements.View(), recordTags);
        !collected) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, collected.Error(), asset);
    }

    PrefabSaveResult result;
    result.objects = encoded.description.objectCount;
    result.roots = static_cast<uint32>(input.roots.Size());
    result.nested = static_cast<uint32>(placements.Size());
    result.crossReferences = static_cast<uint32>(encoded.crossReferences.Size());
    result.issues = issueCount;
    result.missingReferences = dependencies.missing;
    for (const WorldBodySoftUse& use : encoded.softUses) {
        result.selfReference = result.selfReference || use.value.asset == asset;
    }

    // contentRevision v2(11.4절 정규화·15.12절): 자기 참조가 있으면 PrefabSelfReference로 바꾼
    // 본문의 해시다(복제가 자기 참조를 사본 id로 바꿔도 맞다). 두 번째 인코딩의 노드 정보는 저장할
    // 노드 정보와 같아야 한다(콜백 결정성).
    ContentHash revision{};
    if (result.selfReference) {
        auto normalized = ComputePrefabNormalizedRevision(
            allocator, world.Objects(), types, world.Access(), input.roots, input.guids, asset,
            encoded.nodeInfo.View(), composition, failure, nestedTargets);
        if (!normalized) {
            return PrefabEditForward<Out>(failure, normalized.Error(), asset);
        }

        revision = normalized.Value().contentRevision;
    } else if (placements.IsEmpty() && !isVariant && composition.aliases.IsEmpty()) {
        revision = ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
    } else {
        // Name pool은 입력 모양이 world와 같음을 보았다.
        auto counted = ComputePrefabContentRevision(*registry.Names(), encoded.bytes.View(),
                                                    encoded.nodeInfo.View(), composition);
        if (!counted) {
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, counted.Error(), asset);
        }

        revision = counted.Value();
    }

    space.End();

    Array<PrefabSavedNode> savedNodes(allocator);
    if (input.savedNodes != nullptr) {
        if (auto listed = ListSavedNodes(encoded, targets, savedNodes); !listed) {
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, listed.Error(), asset);
        }
    }

    // 세션 밖 추적 인스턴스 경고(15.29.16 R4 — 저장은 계속). 검사가 모두 끝난 뒤라 실패한 저장은
    // 경고를 남기지 않는다(15.29.19절).
    if (auto warned = WarnOutsideInstances(input, level, asset); !warned) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, warned.Error(), asset);
    }

    auto meshBatchSource = FindMeshBatchSource(world, input.roots);
    if (!meshBatchSource) {
        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, meshBatchSource.Error(),
                                   asset);
    }

    BulkDataRef body{};
    if (hasBody) {
        auto staged = set.StageBulk(asset, Move(encoded.bytes));
        if (!staged) {
            return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, staged.Error(), asset);
        }

        body = staged.Value();
    }

    PrefabSaveFields fields;
    fields.body = body;
    fields.encoded = hasBody ? &encoded : nullptr;
    fields.hard = dependencies.hard.View();
    fields.editorOnly = dependencies.editorOnly.View();
    fields.soft = dependencies.soft.View();
    fields.contentRevision = revision;
    fields.base = base;
    fields.overrides = overrides;
    fields.nested = placements.View();
    fields.crossReferences = encoded.crossReferences.View();
    fields.aliases = aliases.View();
    fields.pathAliases = pathAliases.View();
    fields.meshBatchSource = meshBatchSource.Value();
    fields.classTypes = classTypes.View();
    fields.recordTags = recordTags.Tags();
    if (auto written = set.WriteSaveFields(asset, &WritePrefabSaveFields, &fields); !written) {
        // 칸을 바꾸지 못했으면 둔 본문 bulk도 뗀다(패키지 그대로).
        if (hasBody) {
            (void)set.UnstageBulk(asset, body);
        }

        return PrefabEditFail<Out>(failure, AssetDiagnosticCode::None, written.Error(), asset);
    }

    if (lock != nullptr) {
        if (auto saved = set.Save(asset, *lock, EditorSaveOptions{}, nullptr, failure); !saved) {
            return PrefabEditForward<Out>(failure, saved.Error(), asset);
        }
    }

    if (input.savedNodes != nullptr) {
        *input.savedNodes = Move(savedNodes);
    }

    return Result<Out>::Success(result);
}

} // namespace

Guid PrefabVariantEditGuid(AssetId asset) noexcept {
    const GuidByteArray bytes = GuidBytes(asset.value);
    const Span<const uint8> parts[] = {bytes.View()};
    return DeriveGuid(PrefabVariantEditDomain, Span<const Span<const uint8>>(parts, 1));
}

WorldBodyReferenceRules PrefabReferenceRules(AssetId asset) noexcept {
    static const TypeId representatives[] = {GeneratedType<LevelAsset>::Id()};
    WorldBodyReferenceRules rules;
    rules.editorOnlyIgnored = representatives;
    rules.self = asset;
    return rules;
}

Result<PrefabSaveResult> SavePrefab(Allocator& allocator, EditorPackageSet& set,
                                    const AssetDatabaseLock& lock, World& world,
                                    const PrefabSaveInput& input, AssetId asset,
                                    AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (input.savedNodes != nullptr) {
        input.savedNodes->Clear();
    }

    return SavePrefabImpl(allocator, set, &lock, world, input, asset, failure);
}

Result<PrefabSaveResult> WritePrefabPackage(Allocator& allocator, EditorPackageSet& set,
                                            World& world, const PrefabSaveInput& input,
                                            AssetId asset, AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (input.savedNodes != nullptr) {
        input.savedNodes->Clear();
    }

    return SavePrefabImpl(allocator, set, nullptr, world, input, asset, failure);
}

} // namespace rocks
