#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <World/Level.generated.h>
#include <World/Navigation/NavigationBuildStatus.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>
#include "LevelComponentRows.h"
#include "LevelEntityOrder.h"
#include "LevelNavigationLayers.h"
#include "LevelStreamingDescriptors.h"
#include "TryoutLevelNavigation.h"
#include "WorldLayerReading.h"

// 편집기 레벨 저장·열기다(Docs/Design/LevelPackage 3.2절 LP3).
namespace rocks {

namespace {

constexpr LogCategory LogLevelEditing{"LevelAssets"};

template <class T>
Result<T> LevelEditFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                        AssetId asset, AssetId related = {}) noexcept {
    if (failure != nullptr && failure->code == AssetDiagnosticCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
        failure->related = related;
    }

    return Result<T>::Failure(error);
}

// id 패키지의 Package handle이다(열려 있지 않으면 연다).
Result<ObjectHandle> OpenPackage(EditorPackageSet& set, AssetId id,
                                 AssetDiagnostic* failure) noexcept {
    if (const EditorPackageInfo* info = set.Find(id)) {
        return Result<ObjectHandle>::Success(info->package);
    }

    return set.Open(id, nullptr, failure);
}

#if ROCKS_WITH_EDITOR_DATA
// 노드 태그 행을 out 끝에 더한다.
Result<void> CopyLevelNodeTags(Span<const LevelNodeTag> tags, Array<LevelNodeTag>& out) noexcept {
    if (auto reserved = out.TryReserve(out.Size() + tags.Size()); !reserved) {
        return reserved;
    }

    for (const LevelNodeTag& tag : tags) {
        LevelNodeTag copy(out.GetAllocator());
        if (auto assigned = copy.key.TryAssign(tag.key.View()); !assigned) {
            return assigned;
        }

        if (auto assigned = copy.value.TryAssign(tag.value.View()); !assigned) {
            return assigned;
        }

        if (auto assigned = copy.asset.TryAssign(tag.asset); !assigned) {
            return assigned;
        }

        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}
#endif

// 저장 단계가 LevelAsset에 쓰는 값이다(WriteSaveFields 입력).
struct LevelSaveFields {
    BulkDataRef body{};
    const LevelBodyEncodeResult* encoded = nullptr;
    Span<const ObjectHandle> hard;
    Span<const ObjectHandle> editorOnly;
    Span<const SoftObjectRef<>> soft;
    Span<const LevelEntityLevel> entities;
    // 배치 원소가 더하는 노드 타입이다(TypeId 순 — Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절
    // B5).
    Span<const TypeId> placementTypes;
    // 본문 노드가 낸 색인 태그다(LevelNodeTagSink 순 — Docs/Design/Terrain 3.10.4절 TN4d).
    Span<const LevelNodeTag> nodeTags;
    // 옛 참조 원소를 받을 자리다(사본 모드의 Restore — null이면 쓰기 안에서만 둔다).
    Array<ObjectHandle>* previousHard = nullptr;
    Array<ObjectHandle>* previousEditorOnly = nullptr;
    // navigation 데이터 bulk다(navigationExported면 쓰고, 아니면 필드를 그대로 두어 저장이 옛
    // bulk를 옮긴다 — Docs/Design/Navigation 5.6절).
    BulkDataRef navigation{};
    bool navigationExported = false;
    // LevelAsset::navigationOutdated에 쓸 값이다. 비면 옛 값을 그대로 둔다(Navigation 15.6절).
    Optional<bool> navigationOutdated;
    // componentData 행이다(키 순 — 07-ComponentData.ko.md 7.3절, bulk는 이미 staging했거나 이전
    // 저장의 것).
    Span<const LevelComponentData> componentData;
    // 스트리밍 여부와 기술자 행이다(Docs/Design/WorldStreaming 2.5절).
    bool streaming = false;
    Span<const StreamingActorDescriptor> streamingDescriptors;
    // 굽는 레벨 인스턴스와 따로 읽는 레벨 인스턴스다(Docs/Design/WorldStreaming 3.8절 7·3.10절).
    Span<const LevelInstanceRow> embeddedLevels;
    Span<const LevelInstanceRow> standaloneLevels;
};

Result<void> WriteLevelSaveFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle asset, void* user) noexcept {
    const LevelSaveFields& fields = *static_cast<const LevelSaveFields*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelAsset& level = *pointer.Value();
    // 값 필드는 사본을 먼저 만들고(할당 실패면 아무것도 바꾸지 않는다) 이동으로 넣는다.
    Array<WorldBodyType> types(level.bodyTypes.GetAllocator());
    Array<WorldBodySubobject> subobjects(level.bodySubobjects.GetAllocator());
    Array<SoftObjectRef<>> soft(level.softReferences.GetAllocator());
    Array<LevelEntityLevel> entities(level.entityLevels.GetAllocator());
    if (!types.TryAppend(fields.encoded->description.types.View()) ||
        !subobjects.TryAppend(fields.encoded->description.subobjects.View()) ||
        !soft.TryReserve(fields.soft.Size()) || !entities.TryReserve(fields.entities.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<LevelComponentData> componentData(level.componentData.GetAllocator());
    if (auto copied = level_detail::CopyLevelComponentRows(fields.componentData, componentData);
        !copied) {
        return copied;
    }

#if ROCKS_WITH_EDITOR_DATA
    Array<Guid> placementTypes(level.placementTypes.GetAllocator());
    if (!placementTypes.TryAppend(fields.placementTypes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<LevelNodeTag> nodeTags(level.nodeTags.GetAllocator());
    if (auto copied = CopyLevelNodeTags(fields.nodeTags, nodeTags); !copied) {
        return copied;
    }

    Array<StreamingActorDescriptor> descriptors(level.streamingDescriptors.GetAllocator());
    if (auto copied = CopyStreamingDescriptors(fields.streamingDescriptors, descriptors); !copied) {
        return copied;
    }

    Array<LevelInstanceRow> embeddedLevels(level.embeddedLevels.GetAllocator());
    if (auto copied = embeddedLevels.TryAppend(fields.embeddedLevels); !copied) {
        return copied;
    }

    Array<LevelInstanceRow> standaloneLevels(level.standaloneLevels.GetAllocator());
    if (auto copied = standaloneLevels.TryAppend(fields.standaloneLevels); !copied) {
        return copied;
    }
#endif

    for (const SoftObjectRef<>& value : fields.soft) {
        SoftObjectRef<> copy(soft.GetAllocator());
        if (auto assigned = copy.TryAssign(value); !assigned) {
            return assigned;
        }

        (void)soft.TryPushBack(Move(copy));
    }

    for (const LevelEntityLevel& row : fields.entities) {
        LevelEntityLevel copy(entities.GetAllocator());
        copy.entity = row.entity;
        if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
            return assigned;
        }

        (void)entities.TryPushBack(Move(copy));
    }

    // 참조 배열은 옛 원소를 받아 두고 바꾼다 — 실패하면 옛 원소로 되돌린다(값 필드는 아직 그대로라
    // 객체가 옛 본문과 새 의존 표를 함께 갖지 않게 — EditorPackageSet WriteSaveFields 계약).
    Array<ObjectHandle> localHard(types.GetAllocator());
    Array<ObjectHandle>& oldHard =
        fields.previousHard != nullptr ? *fields.previousHard : localHard;
    if (auto replaced = ReplaceReferenceArray(registry, access, asset, level.assetReferences,
                                              fields.hard, oldHard);
        !replaced) {
        return replaced;
    }

#if ROCKS_WITH_EDITOR_DATA
    Array<ObjectHandle> localEditorOnly(types.GetAllocator());
    Array<ObjectHandle>& oldEditorOnly =
        fields.previousEditorOnly != nullptr ? *fields.previousEditorOnly : localEditorOnly;
    if (auto replaced = ReplaceReferenceArray(registry, access, asset, level.editorAssetReferences,
                                              fields.editorOnly, oldEditorOnly);
        !replaced) {
        (void)RestoreReferenceArray(registry, access, asset, level.assetReferences, oldHard.View());
        return replaced;
    }
#endif

    level.body = fields.body;
    level.bodyCodec = WorldBodyCodec::None;
    level.bodyRawBytes = 0;
    level.bodyTypes = Move(types);
    level.bodySubobjects = Move(subobjects);
    level.softReferences = Move(soft);
    level.entityLevels = Move(entities);
    level.componentData = Move(componentData);
#if ROCKS_WITH_EDITOR_DATA
    level.placementTypes = Move(placementTypes);
    level.nodeTags = Move(nodeTags);
    level.streamingDescriptors = Move(descriptors);
    level.embeddedLevels = Move(embeddedLevels);
    level.standaloneLevels = Move(standaloneLevels);
#endif
    level.streaming = fields.streaming;
    level.objectCount = fields.encoded->description.objectCount;
    level.actorCount = fields.encoded->actorCount;
    if (fields.navigationExported) {
        level.navigationData = fields.navigation;
        level.navigationCodec = WorldBodyCodec::None;
        level.navigationRawBytes = 0;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (fields.navigationOutdated.HasValue()) {
        level.navigationOutdated = fields.navigationOutdated.Value();
    }
#endif

    return Result<void>::Success();
}

// 열기 해석에 주는 hook이다(새 스키마 읽기 전용 해석에 hook이 있어야 한다). 형이 바뀐 필드
// 진단만 센다(Docs/Design/ScriptRuntime/39-EI6f3c.ko.md 32.131절 c2-D4 — 그 밖의 진단은 버린다).
class LevelOpenHooks final : public FieldCodecHooks {
public:
    explicit LevelOpenHooks(Allocator& allocator) noexcept : missingTypes(allocator) {
    }

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        if (diagnostic.kind == FieldDiagnosticKind::RetypedField ||
            diagnostic.kind == FieldDiagnosticKind::UnknownStructType) {
            ++retypedFields;
        } else if (diagnostic.kind == FieldDiagnosticKind::SubobjectRecordSkipped) {
            ++skippedRecords;
            return AddMissingTypes(Span<const TypeId>(&diagnostic.valueType, 1));
        }

        return Result<void>::Success();
    }

    // types에서 처음 보는 것을 missingTypes에 TypeId 순으로 넣는다.
    Result<void> AddMissingTypes(Span<const TypeId> types) noexcept {
        for (const TypeId& type : types) {
            usize at = 0;
            while (at < missingTypes.Size() && GuidLess(missingTypes[at], type)) {
                ++at;
            }

            if (at < missingTypes.Size() && missingTypes[at] == type) {
                continue;
            }

            if (auto added = missingTypes.TryInsert(type, at); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    uint32 retypedFields = 0;
    // 저장한 클래스가 등록되지 않아 기본값으로 둔 선언 subobject의 수다.
    uint32 skippedRecords = 0;
    Array<TypeId> missingTypes;
};

// 저장·사본 저장이 함께 쓰는 준비 결과다(안전 지점·검증·본문·의존 표·entityLevels — 1–5단계).
struct PreparedLevelSave {
    explicit PreparedLevelSave(Allocator& allocator) noexcept
        : encoded(allocator), dependencies(allocator), entities(allocator),
          placementTypes(allocator), nodeTags(allocator), previousComponentData(allocator),
          componentDrafts(allocator), streaming(allocator) {
    }

    // body로 LevelAsset 저장 필드 입력을 만든다.
    LevelSaveFields Fields(BulkDataRef body) const noexcept {
        LevelSaveFields fields;
        fields.body = body;
        fields.encoded = &encoded;
        fields.hard = dependencies.hard.View();
        fields.editorOnly = dependencies.editorOnly.View();
        fields.soft = dependencies.soft.View();
        fields.entities = entities.View();
        fields.placementTypes = placementTypes.View();
        fields.nodeTags = nodeTags.Tags();
        fields.streaming = streaming.enabled;
        fields.streamingDescriptors = streaming.descriptors.View();
        fields.embeddedLevels = streaming.embeddedLevels.View();
        fields.standaloneLevels = streaming.standaloneLevels.View();
        return fields;
    }

    LevelBodyEncodeResult encoded;
    WorldBodyDependencies dependencies;
    Array<LevelEntityLevel> entities;
    Array<TypeId> placementTypes;
    LevelNodeTagSink nodeTags;
    // 이전 저장의 componentData 행과 이번 저장 행(07-ComponentData.ko.md 7.3절)이다.
    Array<LevelComponentData> previousComponentData;
    Array<level_detail::LevelComponentDraft> componentDrafts;
    level_detail::LevelStreamingDraft streaming;
    LevelSaveResult result;
    // encoded에 든, 저장하는 지금 대상을 찾지 못한 펼친 노드 참조 행 수다.
    uint32 keptReferences = 0;
};

// 사본 모드의 저장 필드다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.5절 ST4e5b): Write가 옛
// 값을 받아 두고 새 값을 쓰며, Restore가 옛 값으로 되돌린다(WriteCopy 계약 — 집합을 바꾸지 않는다).
class LevelCopyFields final : public EditorCopyFields {
public:
    LevelCopyFields(Allocator& allocator, const LevelSaveFields& fields) noexcept
        : fields_(fields), types_(allocator), subobjects_(allocator), soft_(allocator),
          entities_(allocator), placementTypes_(allocator),
#if ROCKS_WITH_EDITOR_DATA
          nodeTags_(allocator),
#endif
          componentData_(allocator), descriptors_(allocator), embeddedLevels_(allocator),
          standaloneLevels_(allocator), hard_(allocator), editorOnly_(allocator) {
        fields_.previousHard = &hard_;
        fields_.previousEditorOnly = &editorOnly_;
    }

    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle asset) noexcept override {
        // 옛 값을 먼저 받아 둔다(할당 실패면 아무것도 바꾸지 않는다).
        {
            auto borrowed = registry.Resolve<LevelAsset>(access, asset);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto pointer = borrowed.Value().Get();
            if (!pointer) {
                return Result<void>::Failure(pointer.Error());
            }

            const LevelAsset& level = *pointer.Value();
            Array<WorldBodyType> types(level.bodyTypes.GetAllocator());
            Array<WorldBodySubobject> subobjects(level.bodySubobjects.GetAllocator());
            Array<SoftObjectRef<>> soft(level.softReferences.GetAllocator());
            Array<LevelEntityLevel> entities(level.entityLevels.GetAllocator());
            if (!types.TryAppend(level.bodyTypes.View()) ||
                !subobjects.TryAppend(level.bodySubobjects.View()) ||
                !soft.TryReserve(level.softReferences.Size()) ||
                !entities.TryReserve(level.entityLevels.Size())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (const SoftObjectRef<>& value : level.softReferences) {
                SoftObjectRef<> copy(soft.GetAllocator());
                if (auto assigned = copy.TryAssign(value); !assigned) {
                    return assigned;
                }

                (void)soft.TryPushBack(Move(copy));
            }

            for (const LevelEntityLevel& row : level.entityLevels) {
                LevelEntityLevel copy(entities.GetAllocator());
                copy.entity = row.entity;
                if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
                    return assigned;
                }

                (void)entities.TryPushBack(Move(copy));
            }

#if ROCKS_WITH_EDITOR_DATA
            Array<Guid> placementTypes(level.placementTypes.GetAllocator());
            if (!placementTypes.TryAppend(level.placementTypes.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Array<LevelNodeTag> nodeTags(level.nodeTags.GetAllocator());
            if (auto copied = CopyLevelNodeTags(level.nodeTags.View(), nodeTags); !copied) {
                return copied;
            }

            Array<StreamingActorDescriptor> descriptors(level.streamingDescriptors.GetAllocator());
            if (auto copied =
                    CopyStreamingDescriptors(level.streamingDescriptors.View(), descriptors);
                !copied) {
                return copied;
            }

            Array<LevelInstanceRow> embeddedLevels(level.embeddedLevels.GetAllocator());
            if (auto copied = embeddedLevels.TryAppend(level.embeddedLevels.View()); !copied) {
                return copied;
            }

            Array<LevelInstanceRow> standaloneLevels(level.standaloneLevels.GetAllocator());
            if (auto copied = standaloneLevels.TryAppend(level.standaloneLevels.View()); !copied) {
                return copied;
            }

            embeddedLevels_ = Move(embeddedLevels);
            standaloneLevels_ = Move(standaloneLevels);
            placementTypes_ = Move(placementTypes);
            nodeTags_ = Move(nodeTags);
            descriptors_ = Move(descriptors);
#endif
            Array<LevelComponentData> componentData(level.componentData.GetAllocator());
            if (auto copied =
                    level_detail::CopyLevelComponentRows(level.componentData.View(), componentData);
                !copied) {
                return copied;
            }

            componentData_ = Move(componentData);
            types_ = Move(types);
            subobjects_ = Move(subobjects);
            soft_ = Move(soft);
            entities_ = Move(entities);
            body_ = level.body;
            codec_ = level.bodyCodec;
            rawBytes_ = level.bodyRawBytes;
            streaming_ = level.streaming;
            objectCount_ = level.objectCount;
            actorCount_ = level.actorCount;
            navigation_ = level.navigationData;
            navigationCodec_ = level.navigationCodec;
            navigationRawBytes_ = level.navigationRawBytes;
#if ROCKS_WITH_EDITOR_DATA
            navigationOutdated_ = level.navigationOutdated;
#endif
        }

        auto written = WriteLevelSaveFields(registry, access, asset, &fields_);
        written_ = written.IsOk();
        return written;
    }

    void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                 ObjectHandle asset) noexcept override {
        if (!written_) {
            return;
        }

        written_ = false;
        auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
        auto pointer =
            borrowed ? borrowed.Value().Get() : Result<LevelAsset*>::Failure(borrowed.Error());
        if (!pointer) {
            Log::Error(LogLevelEditing,
                       "The level fields written for a level copy could not be restored ({Error}); "
                       "reopen the level package",
                       ErrorCodeName(pointer.Error()));
            return;
        }

        LevelAsset& level = *pointer.Value();
        level.body = body_;
        level.bodyCodec = codec_;
        level.bodyRawBytes = rawBytes_;
        level.bodyTypes = Move(types_);
        level.bodySubobjects = Move(subobjects_);
        level.softReferences = Move(soft_);
        level.entityLevels = Move(entities_);
        level.componentData = Move(componentData_);
#if ROCKS_WITH_EDITOR_DATA
        level.placementTypes = Move(placementTypes_);
        level.nodeTags = Move(nodeTags_);
        level.streamingDescriptors = Move(descriptors_);
        level.embeddedLevels = Move(embeddedLevels_);
        level.standaloneLevels = Move(standaloneLevels_);
#endif
        level.streaming = streaming_;
        level.objectCount = objectCount_;
        level.actorCount = actorCount_;
        level.navigationData = navigation_;
        level.navigationCodec = navigationCodec_;
        level.navigationRawBytes = navigationRawBytes_;
#if ROCKS_WITH_EDITOR_DATA
        level.navigationOutdated = navigationOutdated_;
#endif
        // 실패는 RestoreReferenceArray가 Error 로그로 알린다(패키지를 다시 열어야 한다).
        (void)RestoreReferenceArray(registry, access, asset, level.assetReferences, hard_.View());
#if ROCKS_WITH_EDITOR_DATA
        (void)RestoreReferenceArray(registry, access, asset, level.editorAssetReferences,
                                    editorOnly_.View());
#endif
    }

private:
    LevelSaveFields fields_;
    Array<WorldBodyType> types_;
    Array<WorldBodySubobject> subobjects_;
    Array<SoftObjectRef<>> soft_;
    Array<LevelEntityLevel> entities_;
    Array<Guid> placementTypes_;
#if ROCKS_WITH_EDITOR_DATA
    Array<LevelNodeTag> nodeTags_;
#endif
    Array<LevelComponentData> componentData_;
    Array<StreamingActorDescriptor> descriptors_;
    Array<LevelInstanceRow> embeddedLevels_;
    Array<LevelInstanceRow> standaloneLevels_;
    Array<ObjectHandle> hard_;
    Array<ObjectHandle> editorOnly_;
    BulkDataRef body_{};
    WorldBodyCodec codec_ = WorldBodyCodec::None;
    uint64 rawBytes_ = 0;
    uint32 objectCount_ = 0;
    uint32 actorCount_ = 0;
    BulkDataRef navigation_{};
    WorldBodyCodec navigationCodec_ = WorldBodyCodec::None;
    uint64 navigationRawBytes_ = 0;
    bool navigationOutdated_ = false;
    bool streaming_ = false;
    bool written_ = false;
};

// level의 맵 층마다의 종류를 순서대로 out에 둔다. 읽으려고 연 층 패키지는 닫는다.
Result<void> ReadMapLayerTypes(Allocator& allocator, EditorPackageSet& set, World& world,
                               ObjectHandle level, Array<WorldLayerType>& out) noexcept {
    Array<AssetId> layers(allocator);
    if (auto listed = level_detail::ListMapWorldLayers(world, level, layers); !listed) {
        return listed;
    }

    Array<AssetId> before(allocator);
    if (auto collected = set.CollectOpen(before); !collected) {
        return collected;
    }

    Result<void> read = Result<void>::Success();
    for (const AssetId& layer : layers) {
        auto facts = level_detail::ReadWorldLayer(set, layer);
        read = facts ? out.TryPushBack(facts.Value().type) : Result<void>::Failure(facts.Error());
        if (!read) {
            break;
        }
    }

    auto closed = set.CloseTemporary(before.View());
    return read ? Move(closed) : Move(read);
}

// 저장하는 navmesh에서 뺄 Actor를 out에 둔다(Docs/Design/Navigation 8.8절). 층 에셋은 층이 있는
// 행이 있을 때만 읽는다.
Result<void> ListNavigationExclusions(Allocator& allocator, EditorPackageSet& set, World& world,
                                      ObjectHandle level,
                                      const level_detail::LevelStreamingDraft& streaming,
                                      Array<ObjectHandle>& out) noexcept {
    if (!streaming.enabled || !level_detail::HasLayeredRows(streaming.descriptors.View())) {
        return Result<void>::Success();
    }

    Array<WorldLayerType> layerTypes(allocator);
    if (auto read = ReadMapLayerTypes(allocator, set, world, level, layerTypes); !read) {
        return read;
    }

    return level_detail::FindLayeredNavigationActors(allocator, world, level, layerTypes.View(),
                                                     streaming.descriptors.View(),
                                                     streaming.embeddedLevels.View(), out);
}

#if ROCKS_WITH_EDITOR_DATA
// 저장하기 전에 남은 tile을 짓는 시간의 상한(ms)이다. 상자 하나를 옮기고 바로 저장하는 흔한 경우를
// 끝낸다.
constexpr uint32 SaveNavigationWaitMilliseconds = 1000;

// 저장하는 데이터가 낡았는지 fields에 적는다(Docs/Design/Navigation 15.6절). navigation 데이터를
// 정한 뒤 부른다. 옛 데이터를 그대로 두고 낡았다고 볼 까닭도 없으면 옛 표시를 둔다.
void MarkLevelNavigation(const NavigationSystem& navigation, AssetId asset, bool copy,
                         uint32 pendingTiles, LevelSaveFields& fields) noexcept {
    const NavigationBuildStatus status = navigation.BuildStatus();
    if (!fields.navigationExported) {
        if (status.NeedsFullBuild() || status.pending) {
            fields.navigationOutdated.Emplace(true);
        }

        return;
    }

    // 걷는 영역이 없는 레벨에는 낡을 데이터가 없다.
    const bool outdated = !fields.navigation.IsEmpty() && (status.IsOutdated() || pendingTiles > 0);
    fields.navigationOutdated.Emplace(outdated);
    if (!outdated || copy) {
        return;
    }

    Log::Warning(LogLevelEditing,
                 "Navigation data of level {Level} is saved as outdated ({Reason}, {Count} tiles "
                 "are not built)",
                 asset.value,
                 status.NeedsFullBuild()     ? StringView("the whole navmesh has to be rebuilt")
                 : status.waitingForGeometry ? StringView("some geometry is still being loaded")
                                             : StringView("the last edits are not built yet"),
                 math::Max(status.remainingTiles, pendingTiles));
}
#endif

// 저장할 navigation 데이터를 World의 navigation system에서 내보내 bulk로 둔다(Docs/Design/
// Navigation 5.6절). 저장하는 navmesh에 들지 않는 층의 Actor는 뺀다(8.8절). 내보내지 못하면(이
// 세션에서 짓지 않음·navigation system 없음·오류) fields를 그대로 두어 저장이 옛 bulk를 옮긴다 —
// 내비게이션 때문에 레벨 저장을 막지 않는다. 저장은 남은 tile을 먼저 짓고 낡음 표시를
// 적는다(15.6절). 사본 저장(copy)은 자동 저장이라 기다리지 않는다.
void StageLevelNavigation(Allocator& allocator, EditorPackageSet& set, World& world,
                          ObjectHandle level, AssetId asset, bool copy,
                          const level_detail::LevelStreamingDraft& streaming,
                          LevelSaveFields& fields) noexcept {
    NavigationSystem* navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        Log::Info(LogLevelEditing,
                  "World has no navigation system; the stored navigation data of level {Level} is "
                  "kept",
                  asset.value);
        return;
    }

    Array<ObjectHandle> excluded(allocator);
    if (auto listed = ListNavigationExclusions(allocator, set, world, level, streaming, excluded);
        !listed) {
        Log::Warning(LogLevelEditing,
                     "Actors of level {Level} that are left out of its navigation data by world "
                     "layers could not be listed ({Error}); the stored navigation data is kept",
                     asset.value, ErrorCodeName(listed.Error()));
#if ROCKS_WITH_EDITOR_DATA
        MarkLevelNavigation(*navigation, asset, copy, 0, fields);
#endif
        return;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (!copy) {
        (void)navigation->FinishBuild(SaveNavigationWaitMilliseconds);
    }
#endif

    Array<uint8> bytes(allocator);
    Result<uint32> exported = navigation->ExportLevelData(level, excluded.View(), bytes);
    if (!exported) {
#if ROCKS_WITH_EDITOR_DATA
        MarkLevelNavigation(*navigation, asset, copy, 0, fields);
#endif
        if (exported.Error() == ErrorCode::NotReady || exported.Error() == ErrorCode::Unsupported) {
            Log::Info(LogLevelEditing,
                      "Navigation data of level {Level} was not exported ({Error} - the navmesh "
                      "was not built in this session or the navigation system does not export "
                      "level data); the stored navigation data is kept",
                      asset.value, ErrorCodeName(exported.Error()));
        } else {
            Log::Warning(LogLevelEditing,
                         "Navigation data of level {Level} could not be exported ({Error}); the "
                         "stored navigation data is kept",
                         asset.value, ErrorCodeName(exported.Error()));
        }

        return;
    }

    BulkDataRef stored{};
    if (!bytes.IsEmpty()) {
        auto staged = set.StageBulk(asset, Move(bytes));
        if (!staged) {
#if ROCKS_WITH_EDITOR_DATA
            MarkLevelNavigation(*navigation, asset, copy, 0, fields);
#endif
            Log::Warning(LogLevelEditing,
                         "Navigation data of level {Level} could not be staged ({Error}); the "
                         "stored navigation data is kept",
                         asset.value, ErrorCodeName(staged.Error()));
            return;
        }

        stored = staged.Value();
    }

    fields.navigation = stored;
    fields.navigationExported = true;
#if ROCKS_WITH_EDITOR_DATA
    MarkLevelNavigation(*navigation, asset, copy, exported.Value(), fields);
#endif
}

// entity의 Actor가 world의 level에 있는지다(없는 Actor·Level 조회 실패는 거짓).
bool LevelSaveOwnsEntity(const World& world, ObjectHandle level, const Guid& entity) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    if (actor.IsNull()) {
        return false;
    }

    auto owner = world.GetActorLevel(actor);
    return owner && owner.Value() == level;
}

// 행을 만들 다른 Level 값을 out에 (high, low) 순·중복 없이 채운다(4.4절, Docs/Design/Prefab/
// 31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4): 본문 다른 Level 값(encoded — 이미 정렬)과 배치
// payload 값 가운데 이 Level에 없는 값이다. payload 값은 배치 노드 꼴(placed — 펼친 노드)이나 값
// 자체(레벨 꼴)의 Actor가 이 Level에 있으면 같은 Level 값이다.
Result<void> MergeLevelSaveCrossEntities(const World& world, ObjectHandle level,
                                         Span<const Guid> encoded,
                                         Span<const LevelPlacementEntityValue> placementValues,
                                         Array<Guid>& out) noexcept {
    if (auto appended = out.TryAppend(encoded); !appended) {
        return appended;
    }

    const usize bodyCount = out.Size();
    for (const LevelPlacementEntityValue& value : placementValues) {
        if (LevelSaveOwnsEntity(world, level, value.placed) ||
            LevelSaveOwnsEntity(world, level, value.value)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(value.value); !pushed) {
            return pushed;
        }
    }

    if (out.Size() == bodyCount) {
        return Result<void>::Success();
    }

    algo::Sort(out.View(), &level_entity_order::Less);
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept == 0 || out[kept - 1] != out[index]) {
            out[kept] = out[index];
            ++kept;
        }
    }

    return out.TryResize(kept);
}

// 저장 1–5단계다(SaveLevel·SaveLevelCopy 공용 — 오류는 SaveLevel과 같다).
Result<void> PrepareLevelSave(Allocator& allocator, EditorPackageSet& set, World& world,
                              ObjectHandle level, AssetId asset, AssetDiagnostic* failure,
                              PreparedLevelSave& out) noexcept {
    using Out = void;

    if (set.Index() == nullptr || set.Hooks() == nullptr || asset.IsNull()) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                  asset);
    }

    auto package = OpenPackage(set, asset, failure);
    if (!package) {
        return Result<Out>::Failure(package.Error());
    }

    // 읽기 전용 패키지는 메모리를 바꾸기 전에 거부한다(건너뛰고 연 레벨의 손실 본문이 객체에
    // 들어가지 않게 — Save와 같은 진단).
    if (const EditorPackageInfo* info = set.Find(asset); info != nullptr && info->readOnly) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::NewerVersion,
                                  ErrorCode::Unsupported, asset);
    }

    // 다른 레벨 패키지로 편입한 Level을 이 패키지에 덮어쓰지 않는다(패키지 없는 Level은 된다 — 새
    // 레벨·다른 이름으로 저장).
    auto owner = world.GetLevelAsset(level);
    if (!owner) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, owner.Error(), asset);
    }

    if (!owner.Value().IsNull() && owner.Value() != asset) {
        Log::Error(LogLevelEditing,
                   "Level from package {Owner} cannot be saved into level package {Level}",
                   owner.Value().value, asset.value);
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                  asset, owner.Value());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, representative.Error(),
                                  asset);
    }

    // 이전 entityLevels(대상이 상주하지 않는 값은 이전 행을 이어 쓴다 — 4.4절).
    Array<LevelEntityLevel> previous(allocator);
    {
        auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
        if (!borrowed) {
            return LevelEditFail<Out>(failure,
                                      borrowed.Error() == ErrorCode::TypeMismatch
                                          ? AssetDiagnosticCode::TypeMismatch
                                          : AssetDiagnosticCode::None,
                                      borrowed.Error(), asset);
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, pointer.Error(), asset);
        }

        for (const LevelEntityLevel& row : pointer.Value()->entityLevels) {
            LevelEntityLevel copy(allocator);
            copy.entity = row.entity;
            if (!copy.level.TryAssign(row.level) || !previous.TryPushBack(Move(copy))) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }
        }

        // 이전 componentData 행(같은 byte 행은 그 bulk를 이어 쓴다 — 07-ComponentData.ko.md 7.3절).
        if (auto copied = level_detail::CopyLevelComponentRows(
                pointer.Value()->componentData.View(), out.previousComponentData);
            !copied) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, copied.Error(), asset);
        }
    }

    // 1. 안전 지점(06-World 6.3절): 미룬 일이 남았으면 저장하지 않는다(정리 전이면 파괴 대기
    // Actor가 함께 저장된다). 편집기가 Settle 뒤 다시 부른다.
    if (!world.IsSettled()) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} cannot be saved while the world has pending edits or "
                     "destroys; settle the world and save again",
                     asset.value);
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, asset);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 다른 객체에서 계산해 저장하는 값을 Component가 채운다(Docs/Design/LevelPackage 6.3절).
    if (auto notified = world.NotifyLevelSaving(level); !notified) {
        Log::Error(LogLevelEditing, "Level {Level} components could not prepare the save: {Error}",
                   asset.value, ErrorCodeName(notified.Error()));
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, notified.Error(), asset);
    }
#endif

    // 배치 기록을 펼친 인스턴스에서 다시 만든다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.7절 —
    // 위의 알림과 이것만 저장이 World에서 바꾸는 값이다. 실패하면 저장 실패).
    if (auto synced = world.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Save); !synced) {
        Log::Error(LogLevelEditing, "Level {Level} placements could not be synchronized: {Error}",
                   asset.value, ErrorCodeName(synced.Error()));
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, synced.Error(), asset);
    }

    // 2. 레벨 저장 검증(6.4절 — 쿠킹이 막힐 것을 저장 때 먼저 알린다). 펼친 노드 참조 행도 함께
    // 만든다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.8절 — Level에 남은 행은 쓰지 않는다).
    Array<LevelExpandedReference> expandedReferences(allocator);
    {
        Array<LevelDiagnostic> found(allocator);
        auto checked =
            ValidateLevelForSave(world.Objects(), world.Objects().Types(), world.Access(), level,
                                 LevelCheckPoint::EditorSave, found, &expandedReferences);
        if (!checked) {
            if (checked.Error() != ErrorCode::InvalidArgument || found.IsEmpty()) {
                Log::Error(LogLevelEditing, "Level {Level} save check failed: {Error}", asset.value,
                           ErrorCodeName(checked.Error()));
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, checked.Error(),
                                          asset);
            }

            LogLevelDiagnostics(asset, LevelCheckPoint::EditorSave, found.View());
            auto failed = LevelEditFail<Out>(failure, LevelDiagnosticAssetCode(found[0].code),
                                             ErrorCode::InvalidArgument, asset);
            if (failure != nullptr) {
                failure->detail = found.Size();
            }

            return failed;
        }
    }

    // 대상을 찾지 못해 보관한 행도 저장한다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.16절).
    auto merged = world.MergeKeptReferences(level, expandedReferences);
    if (!merged) {
        Log::Error(LogLevelEditing, "Level {Level} kept references could not be saved: {Error}",
                   asset.value, ErrorCodeName(merged.Error()));
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, merged.Error(), asset);
    }

    out.keptReferences = merged.Value();

    // 3·4. 본문(Editor 구성).
    LevelBodyEncodeResult& encoded = out.encoded;
    if (auto made =
            EncodeLevelBody(allocator, world.Objects(), world.Objects().Types(), world.Access(),
                            level, LevelSaveConfig::Editor, encoded, {}, &expandedReferences);
        !made) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, made.Error(), asset);
    }

    // 리플렉션 밖 native 편집 데이터 행(07-ComponentData.ko.md 7.3절 저장 1–3). hook 오류면
    // 저장하지 않는다(staging 전이라 패키지는 dirty가 아니다).
    if (auto drafted = level_detail::DraftLevelComponentData(
            allocator, world, level, asset, encoded.nodes.View(), out.previousComponentData.View(),
            out.componentDrafts);
        !drafted) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, drafted.Error(), asset);
    }

    level_detail::WarnExpandedLevelComponentData(world, level, asset);

    // 본문 노드가 내는 색인 태그다(Docs/Design/Terrain 3.10.4절 TN4d — hook 오류면 저장하지
    // 않는다).
    if (auto tagged = CollectLevelNodeTags(allocator, *set.Hooks(), world.Objects(), world.Access(),
                                           encoded.nodes.View(), out.nodeTags);
        !tagged) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, tagged.Error(), asset);
    }

    // 태그가 가리키는 에셋도 레벨이 쓴다: 클래스 기본값이라 본문에 적히지 않은 값도 Hard 의존이
    // 되게 plain 쓰임으로 합친다(머티리얼 쿠킹 유도는 Hard 참조자만 본다).
    {
        Array<SoftObjectRef<>> tagged(allocator);
        for (const LevelNodeTag& tag : out.nodeTags.Tags()) {
            SoftObjectRef<> value(allocator);
            if (!value.TryAssign(tag.asset) || !tagged.TryPushBack(Move(value))) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }
        }

        if (auto merged = AddWorldBodyPlainSoftUses(tagged.View(), encoded.softUses); !merged) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, merged.Error(), asset);
        }
    }

    // 스트리밍 기술자(Docs/Design/WorldStreaming 2.5절)와 그 층 에셋의 타입이다.
    if (auto drafted = level_detail::DraftLevelStreaming(allocator, world, level, asset, set,
                                                         set.Hooks(), out.streaming);
        !drafted) {
        Log::Error(LogLevelEditing,
                   "Level {Level} streaming descriptors could not be made: {Error}", asset.value,
                   ErrorCodeName(drafted.Error()));
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, drafted.Error(), asset);
    }

    AssetId wrongLayer{};
    if (auto checked = level_detail::CheckWorldLayerAssets(set, asset, out.streaming.layers.View(),
                                                           wrongLayer);
        !checked) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::TypeMismatch, checked.Error(),
                                  asset, wrongLayer);
    }

    // 배치 원소 payload 안 Soft 쓰임(인코딩이 보지 못한다)을 합친다(Docs/Design/Prefab/
    // 28-Pf7gOverrideMigration.ko.md 16.36.3절 N4).
    // 배치 원소가 더하는 노드 타입도 모은다(레벨 쿠킹 키 — 29-Pf8Cook.ko.md 16.37.3절 B5).
    // 배치 원소 payload 안 Entity 값도 모은다(다른 Level 값의 entityLevels 행 — Docs/Design/Prefab/
    // 31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4).
    Array<LevelPlacementEntityValue> placementEntities(allocator);
    {
        auto collected = world.With<Level>(level, [&](Level& owner) noexcept -> Result<void> {
            if (auto types = CollectLevelPlacementTypes(allocator, set.Hooks(), owner.Placements(),
                                                        out.placementTypes);
                !types) {
                return types;
            }

            if (auto classes =
                    CollectLevelPlacementClassUses(allocator, set.Hooks(), world.Objects().Types(),
                                                   owner.Placements(), out.placementTypes);
                !classes) {
                return classes;
            }

            if (auto entities = CollectLevelPlacementEntityValues(
                    allocator, set.Hooks(), owner.Placements(), placementEntities);
                !entities) {
                return entities;
            }

            if (auto tagged = CollectLevelPlacementRecordTags(allocator, *set.Hooks(),
                                                              owner.Placements(), out.nodeTags);
                !tagged) {
                return tagged;
            }

            return CollectLevelPlacementSoftValues(allocator, world.Objects().Types(), set.Hooks(),
                                                   owner.Placements(), encoded.softUses);
        });
        if (!collected) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, collected.Error(), asset);
        }

        // 본문과 배치에 저장하는 값의 색인 태그다(Docs/Design/Prefab 16.44절).
        auto recorded = CollectLevelGraphRecordTags(allocator, *set.Hooks(), encoded.bytes.View(),
                                                    MakeLevelGraphLimits(), out.nodeTags);
        recorded = recorded ? FinishLevelRecordTags(allocator, *set.Hooks(), out.nodeTags)
                            : Move(recorded);
        if (!recorded) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, recorded.Error(), asset);
        }

        // 본문 값이 고른 클래스도 실행 중에 만들 수 있는 타입이다(SparksRelease 4.1.1절).
        if (auto added = out.placementTypes.TryAppend(encoded.classUses.View()); !added) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, added.Error(), asset);
        }

        SortLevelTypes(out.placementTypes);
    }

    // 5. 의존 표(2.4절 — 공용 분류, 다른 레벨은 Soft).
    WorldBodyDependencies& dependencies = out.dependencies;
    if (auto classified =
            ClassifyWorldBodyDependencies(allocator, set, asset, encoded.softUses.View(),
                                          LevelReferenceRules(asset), dependencies, failure);
        !classified) {
        return Result<Out>::Failure(classified.Error());
    }

    LevelSaveResult& result = out.result;
    result.missingReferences = dependencies.missing;

    // entityLevels(4.4절): 다른 Level 값(본문과 배치 payload)마다 그 Actor가 속한 Level의 레벨
    // 패키지, 상주하지 않으면 이전 행, 둘 다 없으면 경고.
    Array<Guid> crossLevelEntities(allocator);
    if (auto merged = MergeLevelSaveCrossEntities(world, level, encoded.crossLevelEntities.View(),
                                                  placementEntities.View(), crossLevelEntities);
        !merged) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, merged.Error(), asset);
    }

    Array<LevelEntityLevel>& entities = out.entities;
    for (const Guid& entity : crossLevelEntities) {
        AssetId owner{};
        const ObjectHandle actor = world.FindActorByEntityId(entity);
        if (!actor.IsNull()) {
            auto actorLevel = world.GetActorLevel(actor);
            auto levelAsset = actorLevel ? world.GetLevelAsset(actorLevel.Value())
                                         : Result<AssetId>::Failure(actorLevel.Error());
            if (levelAsset) {
                owner = levelAsset.Value();
            }
        }

        LevelEntityLevel row(allocator);
        row.entity = entity;
        if (!owner.IsNull()) {
            if (!row.level.TryAssign(owner, StringView())) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }
        } else {
            // 이전 표도 entity 정렬이다(4.4절 — 저장이 합친 다른 Level 값 순으로 쓴다).
            usize low = 0;
            usize high = previous.Size();
            while (low < high) {
                const usize middle = low + (high - low) / 2;
                const Guid& seen = previous[middle].entity;
                if (seen.high != entity.high ? seen.high < entity.high : seen.low < entity.low) {
                    low = middle + 1;
                } else {
                    high = middle;
                }
            }

            const bool found = low < previous.Size() && previous[low].entity == entity &&
                               row.level.TryAssign(previous[low].level).IsOk();

            if (!found) {
                ++result.unresolvedEntityLevels;
                Log::Warning(LogLevelEditing,
                             "Level {Level} has a reference to entity {Entity} that is not in a "
                             "loaded level and has no saved level; it resolves only when the "
                             "level that holds it is loaded",
                             asset.value, entity);
                continue;
            }
        }

        if (!entities.TryPushBack(Move(row))) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }
    }

    // 행 검증(4.4절): 대상 레벨의 대표 타입이 LevelAsset이어야 한다(색인 판정 — 아직 색인에 없는 새
    // 레벨은 다음 저장에서 본다).
    for (const LevelEntityLevel& row : entities) {
        auto indexed = set.Index()->FindById(row.level.asset);
        if (!indexed) {
            if (indexed.Error() != ErrorCode::NotFound) {
                return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, indexed.Error(),
                                          asset);
            }

            continue;
        }

        if (indexed.Value()->type != GeneratedType<LevelAsset>::Id()) {
            Log::Error(LogLevelEditing,
                       "Level {Level} maps entity {Entity} to asset {Target} that is not a level",
                       asset.value, row.entity, row.level.asset.value);
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::TypeMismatch,
                                      ErrorCode::TypeMismatch, asset, row.level.asset);
        }
    }

    result.objects = encoded.description.objectCount;
    result.actors = encoded.actorCount;
    return Result<void>::Success();
}

// 저장 필드에 쓰지 못했거나 사본에만 쓴 본문·navigation bulk를 뗀다(저장소에 쌓이지 않게 —
// 07-ComponentData.ko.md 7.3절, Strata 19.9절 8). 떼지 못하면 Error 로그다(되돌릴 길이 없다).
void UnstageLevelSaveBulk(EditorPackageSet& set, AssetId asset, const BulkDataRef& body,
                          const LevelSaveFields& fields) noexcept {
    if (auto removed = set.UnstageBulk(asset, body); !removed) {
        Log::Error(LogLevelEditing,
                   "The staged body of level {Level} could not be removed ({Error})", asset.value,
                   ErrorCodeName(removed.Error()));
    }

    if (fields.navigationExported && !fields.navigation.IsEmpty()) {
        if (auto removed = set.UnstageBulk(asset, fields.navigation); !removed) {
            Log::Error(LogLevelEditing,
                       "The staged navigation data of level {Level} could not be removed ({Error})",
                       asset.value, ErrorCodeName(removed.Error()));
        }
    }
}

// 열기의 편입 전 componentData 적용 문맥이다(LevelBodyLoaded user — 07-ComponentData.ko.md 7.3절
// 열기 2).
struct LevelOpenComponentRead {
    Allocator& allocator;
    World& world;
    AssetId asset;
    Span<const level_detail::LevelComponentPending> rows;
    const WorldBodyStage& stage;
    // 저장한 클래스가 등록되지 않아 기본값으로 둔 선언 subobject의 수다.
    uint32 skippedRecords = 0;
    level_detail::LevelComponentMatch match{};
};

// 편입 전 콜백이다: 행마다 노드를 찾아 native 편집 데이터를 읽는다(등록 hook이 읽은 편집 원천을
// 본다). 대조 자체가 실패하면 모든 행을 실패로 센다(읽기 전용 — 저장이 데이터를 지우지 않게).
// 열기를 막지 않으므로 늘 성공을 돌려준다.
Result<void> ApplyLevelOpenComponentData(void* user, ObjectHandle level) noexcept {
    LevelOpenComponentRead& read = *static_cast<LevelOpenComponentRead*>(user);
    ObjectAccessScope scope(read.world.Access());
    level_detail::LevelVanishedRows vanished(read.allocator);
    Result<void> matched = vanished.Collect(read.stage, read.world.Objects(), read.world.Access());
    if (matched) {
        matched = level_detail::MatchLevelComponentRows(
            read.allocator, read.world.Objects(), read.world.Access(), level, read.asset, read.rows,
            read.stage.SkippedNodes() + read.skippedRecords, vanished, read.match, nullptr);
    }

    if (!matched) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} component data could not be matched to its objects ({Error}); "
                     "the level opens read-only",
                     read.asset.value, ErrorCodeName(matched.Error()));
        read.match.failed = static_cast<uint32>(read.rows.Size());
    }

    return Result<void>::Success();
}

} // namespace

Result<LevelSaveResult> SaveLevel(Allocator& allocator, EditorPackageSet& set,
                                  const AssetDatabaseLock& lock, World& world, ObjectHandle level,
                                  AssetId asset, AssetDiagnostic* failure) noexcept {
    using Out = LevelSaveResult;
    PreparedLevelSave prepared(allocator);
    if (auto made = PrepareLevelSave(allocator, set, world, level, asset, failure, prepared);
        !made) {
        return Result<Out>::Failure(made.Error());
    }

    // 6. LevelAsset에 쓰고 7. 저장한다.
    auto body = set.StageBulk(asset, Move(prepared.encoded.bytes));
    if (!body) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, body.Error(), asset);
    }

    Array<LevelComponentData> componentData(allocator);
    Array<BulkDataRef> stagedRows(allocator);
    if (auto staged = level_detail::StageLevelComponentData(set, asset, prepared.componentDrafts,
                                                            componentData, stagedRows);
        !staged) {
        (void)set.UnstageBulk(asset, body.Value());
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, staged.Error(), asset);
    }

    LevelSaveFields fields = prepared.Fields(body.Value());
    fields.componentData = componentData.View();
    StageLevelNavigation(allocator, set, world, level, asset, false, prepared.streaming, fields);
    if (fields.navigationOutdated.HasValue()) {
        prepared.result.navigation = fields.navigationOutdated.Value()
                                         ? SavedLevelNavigation::Outdated
                                         : SavedLevelNavigation::Current;
    }

    // 쓰기가 실패하면 필드는 그대로이므로(WriteLevelSaveFields는 모두 쓰거나 아무것도 쓰지 않는다)
    // 이번에 둔 bulk를 모두 뗀다. 저장(Save) 실패 뒤에는 필드가 이 bulk를 가리키므로 두고, 다음
    // 저장이 같은 byte의 행을 이어 쓴다.
    if (auto written = set.WriteSaveFields(asset, &WriteLevelSaveFields, &fields); !written) {
        level_detail::UnstageLevelComponentData(set, asset, stagedRows.View());
        UnstageLevelSaveBulk(set, asset, body.Value(), fields);
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, written.Error(), asset);
    }

    if (auto saved = set.Save(asset, lock, EditorSaveOptions{}, nullptr, failure); !saved) {
        return Result<Out>::Failure(saved.Error());
    }

    // 파일이 바뀌었으니 사용자가 갈아 끼운 참조는 더 지킬 것이 없다.
    world.DropReplacedReferences(level);
    if (prepared.keptReferences != 0) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} is saved with {Count} references to prefab nodes that are "
                     "missing now; they stay in the file and are null until the nodes come back",
                     asset.value, prepared.keptReferences);
    }

    return Result<Out>::Success(prepared.result);
}

Result<LevelSaveResult> SaveLevelCopy(Allocator& allocator, EditorPackageSet& set, World& world,
                                      ObjectHandle level, AssetId asset, StringView absolutePath,
                                      AssetDiagnostic* failure) noexcept {
    using Out = LevelSaveResult;
    if (set.Find(asset) == nullptr) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::NotFound, asset);
    }

    PreparedLevelSave prepared(allocator);
    if (auto made = PrepareLevelSave(allocator, set, world, level, asset, failure, prepared);
        !made) {
        return Result<Out>::Failure(made.Error());
    }

    // 6. 본문을 저장소에 두고 저장 필드를 사본 쓰기 동안만 쓴다(WriteCopy가 Restore로 되돌린다).
    auto body = set.StageBulk(asset, Move(prepared.encoded.bytes));
    if (!body) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, body.Error(), asset);
    }

    Array<LevelComponentData> componentData(allocator);
    Array<BulkDataRef> stagedRows(allocator);
    if (auto staged = level_detail::StageLevelComponentData(set, asset, prepared.componentDrafts,
                                                            componentData, stagedRows);
        !staged) {
        (void)set.UnstageBulk(asset, body.Value());
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, staged.Error(), asset);
    }

    LevelSaveFields saveFields = prepared.Fields(body.Value());
    saveFields.componentData = componentData.View();
    StageLevelNavigation(allocator, set, world, level, asset, true, prepared.streaming, saveFields);
    LevelCopyFields fields(allocator, saveFields);
    const Result<void> written = set.WriteCopy(asset, absolutePath, &fields, nullptr, failure);
    // 이 사본을 위해 새로 둔 행 bulk도 뗀다(07-ComponentData.ko.md 7.3절 — 이어 쓴 이전 행은
    // 그대로).
    level_detail::UnstageLevelComponentData(set, asset, stagedRows.View());
    // 본문·navigation bulk는 사본에만 있다 — 떼어 자동 저장마다 메모리가 쌓이지 않게 한다.
    UnstageLevelSaveBulk(set, asset, body.Value(), saveFields);

    if (!written) {
        return Result<Out>::Failure(written.Error());
    }

    return Result<Out>::Success(prepared.result);
}

namespace {

#if ROCKS_WITH_EDITOR_DATA
// 편집하려고 여는 주 레벨이 저장한 navmesh로 열리게 한다(Docs/Design/Navigation 15.4절).
bool OpensWithNavigation(const World& world, bool main,
                         const LevelInstanceOpen* instance) noexcept {
    return main && instance == nullptr && world.Kind() == WorldKind::Editor &&
           world.GetNavigationSystem() != nullptr;
}

// 저장한 navigation 데이터를 읽는다. 읽지 못해도 레벨은 연다 — navigation을 지은 적 없는 레벨과
// 같고, 다시 지으면 된다.
LevelNavigationData ReadNavigationToOpen(Allocator& allocator, EditorPackageSet& set,
                                         AssetId asset) noexcept {
    Array<uint8> bytes(allocator);
    const Result<bool> read = level_detail::ReadStoredLevelNavigation(set, asset, bytes);
    if (!read) {
        Log::Warning(LogLevelEditing,
                     "Stored navigation data of level {Level} could not be read ({Error}); the "
                     "level opens without it",
                     asset.value, ErrorCodeName(read.Error()));
        return LevelNavigationData{};
    }

    if (bytes.IsEmpty()) {
        return LevelNavigationData{};
    }

    LevelNavigationData data = LevelNavigationData::Own(Move(bytes));
    data.SetOutdated(read.Value());
    return data;
}

// 저장할 때 층 때문에 뺀 Actor는 저장한 navmesh에 없다. navigation system에 그 Actor를 알려 그
// 자리를 다시 짓게 한다(15.4절).
void RefreshLayeredNavigation(Allocator& allocator, EditorPackageSet& set, World& world,
                              ObjectHandle level, AssetId asset) noexcept {
    level_detail::LevelStreamingDraft streaming(allocator);
    Array<ObjectHandle> excluded(allocator);
    Result<void> listed = level_detail::ReadSavedLevelStreaming(set, asset, streaming);
    if (listed) {
        listed = ListNavigationExclusions(allocator, set, world, level, streaming, excluded);
    }

    if (!listed) {
        Log::Warning(LogLevelEditing,
                     "Actors of level {Level} that are left out of its stored navigation data by "
                     "world layers could not be listed ({Error}); rebuild navigation to see them "
                     "in the navmesh",
                     asset.value, ErrorCodeName(listed.Error()));
        return;
    }

    if (!excluded.IsEmpty()) {
        world.GetNavigationSystem()->RefreshStoredActors(level, excluded.View());
    }
}
#endif

// 레벨을 여는 두 길이 함께 쓰는 본체다. instance가 null이면 편집하려고 여는 것(OpenLevel — 수리,
// 읽기 전용·dirty 표시), 아니면 원본을 고치지 않는 열기다: 레벨 인스턴스(OpenLevelInstance)이거나,
// 인스턴스 Guid가 비었으면 주인 없는 Level(OpenLevelDetached)이다.
Result<LevelOpenResult> OpenLevelBody(Allocator& allocator, EditorPackageSet& set, World& world,
                                      AssetId asset, bool main, const LevelInstanceOpen* instance,
                                      AssetDiagnostic* failure,
                                      Array<TypeId>* skippedTypes) noexcept {
    using Out = LevelOpenResult;
    if (skippedTypes != nullptr) {
        skippedTypes->Clear();
    }

    auto package = OpenPackage(set, asset, failure);
    if (!package) {
        return Result<Out>::Failure(package.Error());
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package.Value(), StringView());
    if (!representative) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, representative.Error(),
                                  asset);
    }

    BulkDataRef body{};
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
    // 레벨 조명 자료 id다(Docs/Design/Ignis 14.6.7절 — 로드는 조명 등록부가 한다).
    AssetId lightingData{};
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    Array<LevelComponentData> componentRows(allocator);
    {
        auto borrowed = registry.Resolve<LevelAsset>(access, representative.Value());
        if (!borrowed) {
            return LevelEditFail<Out>(failure,
                                      borrowed.Error() == ErrorCode::TypeMismatch
                                          ? AssetDiagnosticCode::TypeMismatch
                                          : AssetDiagnosticCode::None,
                                      borrowed.Error(), asset);
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, pointer.Error(), asset);
        }

        body = pointer.Value()->body;
        codec = pointer.Value()->bodyCodec;
        rawBytes = pointer.Value()->bodyRawBytes;
        lightingData = pointer.Value()->lightingData.asset;
        if (!types.TryAppend(pointer.Value()->bodyTypes.View()) ||
            !subobjects.TryAppend(pointer.Value()->bodySubobjects.View())) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }

        if (auto copied = level_detail::CopyLevelComponentRows(
                pointer.Value()->componentData.View(), componentRows);
            !copied) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, copied.Error(), asset);
        }
    }

    // 행 표 형식(07-ComponentData.ko.md 7.2절 — 키 순·중복·상한)이 깨졌으면 패키지 손상이다.
    if (auto checked = CheckLevelComponentDataTable(componentRows.View(), asset); !checked) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::CorruptPackage, checked.Error(),
                                  asset);
    }

    const EditorPackageInfo* info = set.Find(asset);
    if (info == nullptr || info->store == nullptr) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::NotFound, asset);
    }

    auto stored = info->store->ReadBulk(body);
    if (!stored) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::CorruptPackage, stored.Error(),
                                  asset);
    }

    Array<uint8> scratch(allocator);
    auto bytes = DecodeWorldBodyBytes(codec, rawBytes, MaxLevelBodyBytes, stored.Value(), scratch);
    if (!bytes) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::CorruptPackage, bytes.Error(),
                                  asset);
    }

    // componentData 행 byte를 편입 전에 모두 읽는다(편입 뒤에는 info를 쓰지 않는다 — 7.3절 열기 1).
    // 행 하나의 읽기 실패는 대조가 Warning과 실패 수로 알린다.
    Array<level_detail::LevelComponentPending> componentPending(allocator);
    if (auto read = level_detail::ReadLevelComponentRows(*info->store, componentRows.View(),
                                                         componentPending);
        !read) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, read.Error(), asset);
    }

    // 해석(Editor 구성 — 미해결 이벤트 바인딩 보존, 모르는 타입 건너뛰기 — 2.5절 LP9).
    LevelOpenHooks hooks(allocator);
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Editor;
    options.keepUnresolvedEventBindings = true;
    options.hooks = &hooks;
    options.skipUnknownTypes = true;
    options.retypedField = RetypedFieldPolicy::SkipAndReport;
    options.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
    options.diagnostic = &code;
    auto stage =
        BeginLevelBody(allocator, world.Objects(), world.Objects().Types(), world.Access(),
                       bytes.Value(), WorldBodyTables{types.View(), subobjects.View()}, options);
    if (!stage) {
        return LevelEditFail<Out>(failure, code, stage.Error(), asset);
    }

    if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
        return LevelEditFail<Out>(failure, code, valid.Error(), asset);
    }

    if (skippedTypes != nullptr) {
        Result<void> copied = hooks.AddMissingTypes(stage.Value()->SkippedTypes());
        if (copied) {
            copied = skippedTypes->TryAppend(hooks.missingTypes.View());
        }

        if (!copied) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, copied.Error(), asset);
        }
    }

    // 편입 뒤에는 앞서 얻은 info(EditorPackageInfo — 다음 Open까지 유효)를 쓰지 않는다: 배치 spawn
    // hook이 원형 공급으로 패키지를 열 수 있다(Docs/Design/Prefab 14.7절 PF5e2).
    LevelAdoptOptions adopt;
    const bool isDetached = instance != nullptr && instance->instance == Guid{};
    if (!isDetached) {
        adopt.levelAsset = asset;
        adopt.lightingData = lightingData;
    }

    adopt.main = main;
    if (instance != nullptr) {
        adopt.levelInstanceGuid = instance->instance;
        adopt.levelTransform = instance->transform;
    }

#if ROCKS_WITH_EDITOR_DATA
    const bool opensNavigation = OpensWithNavigation(world, main, instance);
    if (opensNavigation) {
        adopt.navigationData = ReadNavigationToOpen(allocator, set, asset);
    }

#endif
    LevelOpenComponentRead componentRead{
        allocator, world, asset, componentPending.View(), *stage.Value(), hooks.skippedRecords};
    // 편집 World는 편입 전에 WorldSettings를 수리한다(Docs/Design/WorldSettings 4.3절).
    LevelBodyAdoptChecks checks;
    checks.level = asset;
    checks.repairWorldSettings = instance == nullptr && world.Kind() == WorldKind::Editor;
    auto prepared = PrepareLevelBody(allocator, world, *stage.Value(), Move(adopt), checks,
                                     LevelBodyLoaded{&ApplyLevelOpenComponentData, &componentRead});
    if (!prepared) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, prepared.Error(), asset);
    }

    const LevelWorldSettingsRepair repair = prepared.Value().WorldSettingsRepair();
    auto adopted = AdoptPreparedLevel(world, Move(prepared.Value()));
    if (!adopted) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, adopted.Error(), asset);
    }

#if ROCKS_WITH_EDITOR_DATA
    if (opensNavigation) {
        RefreshLayeredNavigation(allocator, set, world, adopted.Value().level, asset);
    }

#endif
    LevelOpenResult result;
    result.level = adopted.Value().level;
    result.actors = adopted.Value().actors;
    result.skippedObjects = stage.Value()->SkippedNodes();
    result.skippedRecords = hooks.skippedRecords;
    result.vanishedSubobjects = static_cast<uint32>(stage.Value()->VanishedNodes().Size());
    result.droppedEntries = adopted.Value().droppedEntries;
    result.failedActors = adopted.Value().failedActors;
    result.failedPlacements = adopted.Value().failedPlacements;
    result.orphanedReferences = adopted.Value().orphanedReferences;
    result.keptReferences = adopted.Value().keptReferences;
    result.failedComponentData = componentRead.match.failed;
    result.worldSettingsRepair = repair;
    result.retypedFields = hooks.retypedFields;
    // 열린 내용이 파일과 같지 않으면 읽기 전용이다(6.6절 LP-W9 — 저장이 그것을 조용히 지우지 않게).
    // 펼치지 못한 배치만으로는 아니다: 배치 hook 계약상 저장 sync가 그 원소를 원래 byte 그대로 다시
    // 내거나 저장을 거부하고(hook이 통째로 실패하면 World가 저장 sync를 거부한다), hook·sync가 없는
    // 타입은 World가 원소를 그대로 둔다(Prefab 16.6a절 — UE도 깨진 참조 Actor를 둔 채 저장한다).
    // 고아 참조 행도 World가 보관해 저장이 다시 내므로 읽기 전용이 아니다(Prefab 16.45.16절).
    // 보관하지 못한 고아가 함께 있으면 그 행이 펼치지 못한 배치의 노드를 가리켰을 수 있어 읽기
    // 전용이다. sync가 묶인 hook이 통째로 실패한 원소가 있으면 저장 sync가 거부되므로 처음부터 읽기
    // 전용이다 (편집한 뒤 저장에서야 막히지 않게).
    const bool orphanedByFailedPlacement =
        result.failedPlacements != 0 && result.orphanedReferences != result.keptReferences;
    auto unkept = world.GetUnkeptLevelPlacements(result.level);
    if (!unkept) {
        return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, unkept.Error(), asset);
    }

    result.unkeptPlacements = unkept.Value();
    // 등록되지 않은 타입 때문에 뺀 객체는 사용자가 버리기로 하면 저장할 수 있다. 빈 원소
    // (droppedEntries)는 그 결과이고, 나머지 까닭은 버릴 수 없다(Docs/Design/BuildTargets 3.15절).
    const bool keepsReadOnly = stage.Value()->ReadOnly() || adopted.Value().brokenLinks != 0 ||
                               result.failedActors != 0 || result.unkeptPlacements != 0 ||
                               result.failedComponentData != 0 || orphanedByFailedPlacement ||
                               repair.droppedFields != 0 || result.retypedFields != 0;
    const bool skipped = result.skippedObjects != 0 || result.skippedRecords != 0;
    result.readOnly = keepsReadOnly || skipped || result.droppedEntries != 0;
    // 인스턴스로 읽기만 하는 열기는 패키지의 상태를 바꾸지 않는다(부르는 쪽이 결과를 보고 정한다).
    if (instance != nullptr) {
        if (result.readOnly || result.failedPlacements != 0 || result.orphanedReferences != 0) {
            Log::Warning(LogLevelEditing,
                         "Level {Level} opened without editing is not complete ({Skipped} objects "
                         "skipped, {Records} subobjects reset, {Dropped} entries dropped, {Failed} "
                         "actors failed, "
                         "{FailedPlacements} placements failed, {Unkept} placements not kept, "
                         "{Orphaned} orphaned references, {FailedData} component data rows not "
                         "applied, {Retyped} retyped fields, body read-only: {BodyReadOnly})",
                         asset.value, result.skippedObjects, result.skippedRecords,
                         result.droppedEntries, result.failedActors, result.failedPlacements,
                         result.unkeptPlacements, result.orphanedReferences,
                         result.failedComponentData, result.retypedFields,
                         stage.Value()->ReadOnly());
        }

        return Result<Out>::Success(result);
    }

    // 배치 hook이 패키지를 열 수 있어 다시 찾는다.
    const EditorPackageInfo* current = set.Find(asset);
    result.canRemoveSkipped = skipped && !keepsReadOnly && current != nullptr &&
                              !current->readOnly && !current->writeProtected;
    if (result.skippedRecords != 0) {
        Log::Warning(LogLevelEditing,
                     "Level {Level}: {Count} components were saved with a class that is not "
                     "registered; they show the defaults of their owner's class",
                     asset.value, result.skippedRecords);
    }

    // 수리로 클래스를 바꾸며 옛 값을 버렸으면 읽기 전용이다(값을 잃은 채 저장되지 않게 —
    // WorldSettings 4.3절). 두 길: 설정 클래스를 되돌리거나 읽기 전용을 풀고 그대로 저장한다.
    if (repair.droppedFields != 0) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} opened read-only: replacing its WorldSettings class dropped "
                     "{Dropped} values; restore the project WorldSettings class to keep them, or "
                     "clear read-only and save to accept the loss",
                     asset.value, repair.droppedFields);
    }

    // 형이 바뀐 필드는 클래스 기본값으로 읽었다(저장하면 옛 값을 잃는다 — 32.131절 c2-D4).
    // 안내는 지금 할 수 있는 동작까지다(c2-D11 b — 읽기 전용 풀기 명령은 Strata 후속).
    if (result.retypedFields != 0) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} opened read-only: {Retyped} stored field values changed type "
                     "or use types that are not registered; they were reset; restore the old types "
                     "to keep them",
                     asset.value, result.retypedFields);
    }

    if (result.readOnly) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} opened read-only ({Skipped} objects skipped, {Records} "
                     "subobjects reset, {Dropped} entries dropped, {Failed} actors failed, "
                     "{FailedPlacements} placements failed with "
                     "{Orphaned} orphaned references, {Unkept} placements not kept, "
                     "{FailedData} component data rows not applied); saving would lose data",
                     asset.value, result.skippedObjects, result.skippedRecords,
                     result.droppedEntries, result.failedActors, result.failedPlacements,
                     result.orphanedReferences, result.unkeptPlacements,
                     result.failedComponentData);
        if (auto marked = set.MarkReadOnly(asset); !marked) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, marked.Error(), asset);
        }
    } else if (result.failedPlacements != 0 || result.keptReferences != 0) {
        Log::Warning(LogLevelEditing,
                     "Level {Level} has {FailedPlacements} placements that could not be expanded "
                     "and {Kept} references to prefab nodes that were not found; they are kept and "
                     "saved unchanged",
                     asset.value, result.failedPlacements, result.keptReferences);
    }

    // 수리가 본문을 고쳤으면 다시 저장해야 한다(0번 옮김만이어도 저장 byte가 바뀐다 — 4.3절).
    if (repair.Changed() && !result.readOnly) {
        if (auto marked = set.MarkDirty(asset); !marked) {
            return LevelEditFail<Out>(failure, AssetDiagnosticCode::None, marked.Error(), asset);
        }
    }

    return Result<Out>::Success(result);
}

} // namespace

Result<LevelOpenResult> OpenLevel(Allocator& allocator, EditorPackageSet& set, World& world,
                                  AssetId asset, AssetDiagnostic* failure, bool main,
                                  Array<TypeId>* skippedTypes) noexcept {
    return OpenLevelBody(allocator, set, world, asset, main, nullptr, failure, skippedTypes);
}

Result<LevelOpenResult> OpenLevelInstance(Allocator& allocator, EditorPackageSet& set, World& world,
                                          AssetId asset, const LevelInstanceOpen& instance,
                                          AssetDiagnostic* failure) noexcept {
    if (instance.instance == Guid{}) {
        Log::Error(LogLevelEditing, "Level {Level} cannot be opened as an instance without an id",
                   asset.value);
        return LevelEditFail<LevelOpenResult>(failure, AssetDiagnosticCode::None,
                                              ErrorCode::InvalidArgument, asset);
    }

    return OpenLevelBody(allocator, set, world, asset, false, &instance, failure, nullptr);
}

Result<LevelOpenResult> OpenLevelDetached(Allocator& allocator, EditorPackageSet& set, World& world,
                                          AssetId asset, AssetDiagnostic* failure) noexcept {
    const LevelInstanceOpen detached;
    return OpenLevelBody(allocator, set, world, asset, false, &detached, failure, nullptr);
}

Result<void> SyncLevelsForTryout(World& edit) noexcept {
    if (edit.Kind() != WorldKind::Editor) {
        Log::Error(LogLevelEditing,
                   "Tryout placement sync needs an editor world; world kind {Kind} has no editor "
                   "placement records to carry",
                   static_cast<uint32>(edit.Kind()));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 파괴 대기 Actor·Level이 남은 채로 sync하지 않는다(저장 길의 안전 지점과 같다 — 여기서는
    // 거부하지 않고 정리한다. Tryout 시작은 편집기가 부르는 한 번의 동작이다).
    if (!edit.IsSettled()) {
        if (auto settled = edit.Settle(); !settled) {
            Log::Error(LogLevelEditing,
                       "Editor world could not settle pending work before tryout placement sync: "
                       "{Error}",
                       ErrorCodeName(settled.Error()));
            return settled;
        }
    }

    // sync가 Level 목록을 바꾸지 않지만 순회 중 hook이 무엇을 요청해도 안전하게 handle을 먼저
    // 모은다.
    Array<ObjectHandle> levels(edit.Objects().ObjectAllocator());
    bool listed = true;
    edit.ForEachLevel(
        [&](ObjectHandle level) noexcept { listed = listed && levels.TryPushBack(level).IsOk(); });
    if (!listed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle level : levels) {
#if ROCKS_WITH_EDITOR_DATA
        if (auto notified = edit.NotifyLevelSaving(level); !notified) {
            auto asset = edit.GetLevelAsset(level);
            Log::Error(LogLevelEditing,
                       "Level {Level} components could not prepare the tryout: {Error}",
                       asset ? asset.Value().value : Guid{}, ErrorCodeName(notified.Error()));
            return notified;
        }
#endif

        if (auto synced = edit.SyncLevelPlacements(level, LevelPlacementSyncPurpose::Tryout);
            !synced) {
            auto asset = edit.GetLevelAsset(level);
            Log::Error(LogLevelEditing,
                       "Level {Level} placements could not be synchronized for tryout: {Error}",
                       asset ? asset.Value().value : Guid{}, ErrorCodeName(synced.Error()));
            return synced;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
