#include <AssetTextSource/EditorPackageTextSource.h>

#include "AssetTextSourceAllocator.h"
#include "AssetTextSourceGather.h"
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetTextSource/PrefabArchetypeTexts.h>
#include <AssetTextSource/PrefabOverrideTextGather.h>
#include <AssetTextSource/WorldBodyTextGather.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Object/ObjectAccessContext.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabResolve.h>
#include <WorldBody/WorldBody.h>

// 에디터 패키지 집합 에셋 공급(Docs/Design/Localization 7.3절 "LZ5c3d2d 구현 규칙" d2d3).
namespace rocks {

namespace {

constexpr LogCategory LogPackageTextSource{"AssetTextSource"};

// 실패 reason의 단계 이름이다(영어 — 오류 이름은 명령이 따로 찍는다).
constexpr StringView StageOpen = "open";
constexpr StringView StagePackage = "package texts";
constexpr StringView StageRepresentative = "representative asset";
constexpr StringView StageLevelBody = "level body";
constexpr StringView StagePrefabBody = "prefab body";
constexpr StringView StagePlacement = "level placement";
constexpr StringView StageVariant = "prefab variant";
constexpr StringView StageNested = "prefab nested instance";
constexpr StringView StageClose = "close";

// 경로 구분 글자다(Content 폴더와 색인 fileName을 잇는다).
constexpr StringView PackageFileSeparator = "/";

// 공급 마운트의 에셋 마운트다(범위 밖 값은 InvalidArgument).
Result<AssetMount> PackageSourceMount(TextSyncAssetMount mount) noexcept {
    switch (mount) {
    case TextSyncAssetMount::Engine:
        return Result<AssetMount>::Success(AssetMount::Engine);
    case TextSyncAssetMount::Game:
        return Result<AssetMount>::Success(AssetMount::Game);
    }

    return Result<AssetMount>::Failure(ErrorCode::InvalidArgument);
}

char FoldPackageFolderChar(char c, bool foldCase) noexcept {
    if (c == '\\') {
        return '/';
    }

    if (foldCase && c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }

    return c;
}

// 두 폴더 경로가 같은 폴더인지다(정규화 뒤 구분자를 맞추고, Windows는 대소문자를 무시한다).
Result<bool> SamePackageFolder(StringView left, StringView right) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    auto normalLeft = Path::Normalize(allocator, left);
    if (!normalLeft) {
        return Result<bool>::Failure(normalLeft.Error());
    }

    auto normalRight = Path::Normalize(allocator, right);
    if (!normalRight) {
        return Result<bool>::Failure(normalRight.Error());
    }

    const StringView a = normalLeft.Value().View();
    const StringView b = normalRight.Value().View();
    if (a.ByteCount() != b.ByteCount()) {
        return Result<bool>::Success(false);
    }

    const bool foldCase = Path::HostStyle() == PathStyle::Windows;
    for (usize index = 0; index < a.ByteCount(); ++index) {
        if (FoldPackageFolderChar(a.Data()[index], foldCase) !=
            FoldPackageFolderChar(b.Data()[index], foldCase)) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

// 실패 reason을 `<stage><context>`로 둔다(할당 실패면 비운 채 둔다 — reason은 비어도 된다).
void SetPackageReason(String& reason, StringView stage, StringView context) noexcept {
    reason.Clear();
    if (!reason.TryAppend(stage) || !reason.TryAppend(context)) {
        reason.Clear();
    }
}

// 대표 에셋의 본문 종류다.
enum class PackageBodyKind : uint8 {
    None,
    Level,
    Prefab
};

// 한 GatherAsset 안에서 원형마다 한 번 센 빼기 키다(원형 포인터로 찾는다 — 키가 원형을 쥐므로
// 포인터가 재사용되지 않는다).
class ArchetypeKeyMemo {
public:
    ArchetypeKeyMemo() noexcept : keys_(detail::AssetTextSourceAllocator()) {
    }

    Result<const PrefabArchetypeTexts*>
    Find(TypeRegistry& types, NamePool& names,
         const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        for (const UniquePtr<PrefabArchetypeTexts>& keys : keys_) {
            if (keys->Archetype() == archetype.Get()) {
                return Result<const PrefabArchetypeTexts*>::Success(keys.Get());
            }
        }

        auto made = UniquePtr<PrefabArchetypeTexts>::TryMake(detail::AssetTextSourceAllocator());
        if (!made) {
            return Result<const PrefabArchetypeTexts*>::Failure(made.Error());
        }

        if (auto counted = GatherPrefabArchetypeTexts(types, names, archetype, *made.Value());
            !counted) {
            return Result<const PrefabArchetypeTexts*>::Failure(counted.Error());
        }

        const PrefabArchetypeTexts* found = made.Value().Get();
        if (auto pushed = keys_.TryPushBack(Move(made.Value())); !pushed) {
            return Result<const PrefabArchetypeTexts*>::Failure(pushed.Error());
        }

        return Result<const PrefabArchetypeTexts*>::Success(found);
    }

private:
    Array<UniquePtr<PrefabArchetypeTexts>> keys_;
};

// GatherAsset 한 번의 상태다.
struct PackageGatherRun {
    TypeRegistry& types;
    NamePool& names;
    EditorPackageSet& set;
    PrefabArchetypeCache& cache;
    PrefabEditorArchetypes& archetypes;
    const LevelScriptRegistryBinder* binder = nullptr;
    const TextSyncAssetEntry& entry;
    StringView asset;
    AssetTextGatherResult& out;
    ArchetypeKeyMemo keys;
    // 실패한 단계와 그 문맥이다(reason — 문맥은 override 집합 단계만).
    StringView stage;
    String context{detail::AssetTextSourceAllocator()};

    Result<void> Fail(StringView failed, ErrorCode error) noexcept {
        stage = failed;
        return Result<void>::Failure(error);
    }

    // override 집합 단계의 실패다(문맥 ` <site> (prefab <AssetId>)`·` <site> (no prefab)` — 문맥을
    // 짓지 못하면 단계만 남는다).
    Result<void> FailSet(StringView failed, StringView site, AssetId prefab,
                         ErrorCode error) noexcept {
        Allocator& allocator = detail::AssetTextSourceAllocator();
        auto text = prefab.IsNull() ? TryFormat(allocator, " {} (no prefab)", site)
                                    : TryFormat(allocator, " {} (prefab {})", site, prefab.value);
        context.Clear();
        if (text) {
            context = Move(text.Value());
        }

        return Fail(failed, error);
    }

    // id의 편집기 원형이다(공급의 캐시).
    Result<SharedPtr<const PrefabArchetype>> Archetype(AssetId id) noexcept {
        return GetPrefabArchetypeById(cache, MakeEditorPrefabResolveSources(archetypes),
                                      detail::AssetTextSourceAllocator(), types,
                                      ClassDefaultsConfiguration::Editor, id);
    }

    // site 자리의 override 집합 하나를 기준 prefab 원형에 펼쳐 모은다. 빈 참조는 집합이 비어도
    // CorruptData다(저장 계약 위반). 빈 집합은 모을 것이 없다 — 원형을 풀지 않는다.
    Result<void> GatherSet(StringView failed, StringView site, AssetId prefab,
                           const PrefabOverrideSet& set) noexcept {
        if (prefab.IsNull()) {
            return FailSet(failed, site, prefab, ErrorCode::CorruptData);
        }

        if (IsEmptyPrefabOverrideSet(set)) {
            return Result<void>::Success();
        }

        auto base = Archetype(prefab);
        if (!base) {
            return FailSet(failed, site, prefab, base.Error());
        }

        Allocator& allocator = detail::AssetTextSourceAllocator();
        Array<SharedPtr<const PrefabArchetype>> nested(allocator);
        for (const PrefabAddedNode& added : set.added) {
            if (added.kind != PrefabAddedNodeKind::NestedInstance) {
                continue;
            }

            if (added.prefab.asset.IsNull()) {
                return FailSet(failed, site, added.prefab.asset, ErrorCode::CorruptData);
            }

            auto inner = Archetype(added.prefab.asset);
            if (!inner) {
                return FailSet(failed, site, added.prefab.asset, inner.Error());
            }

            if (auto pushed = nested.TryPushBack(Move(inner.Value())); !pushed) {
                return FailSet(failed, site, prefab, pushed.Error());
            }
        }

        Array<const PrefabArchetypeTexts*> row(allocator);
        if (auto reserved = row.TryReserve(1 + nested.Size()); !reserved) {
            return FailSet(failed, site, prefab, reserved.Error());
        }

        auto baseKeys = keys.Find(types, names, base.Value());
        if (!baseKeys) {
            return FailSet(failed, site, prefab, baseKeys.Error());
        }

        (void)row.TryPushBack(baseKeys.Value());
        for (const SharedPtr<const PrefabArchetype>& inner : nested) {
            auto innerKeys = keys.Find(types, names, inner);
            if (!innerKeys) {
                return FailSet(failed, site, prefab, innerKeys.Error());
            }

            (void)row.TryPushBack(innerKeys.Value());
        }

        PrefabOverrideTextInput input;
        input.types = &types;
        input.names = &names;
        input.archetype = base.Value();
        input.set = &set;
        input.nested = nested.View();
        input.site = site;
        input.asset = asset;
        input.file = entry.file.View();
        input.archetypeTexts = row.View();
        if (auto gathered = GatherPrefabOverrideTexts(input, out); !gathered) {
            return FailSet(failed, site, prefab, gathered.Error());
        }

        return Result<void>::Success();
    }

    // Guid 표준형 자리 글자로 GatherSet을 부른다.
    Result<void> GatherSetAt(StringView failed, const Guid& site, AssetId prefab,
                             const PrefabOverrideSet& set) noexcept {
        String text(detail::AssetTextSourceAllocator());
        if (auto appended = detail::AppendGuidText(site, text); !appended) {
            return Fail(failed, appended.Error());
        }

        return GatherSet(failed, text.View(), prefab, set);
    }

    Result<void> GatherLevel(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle representative) noexcept {
        Allocator& allocator = detail::AssetTextSourceAllocator();
        BulkDataRef body{};
        WorldBodyCodec codec = WorldBodyCodec::None;
        uint64 rawBytes = 0;
        Array<WorldBodyType> bodyTypes(allocator);
        Array<WorldBodySubobject> bodySubobjects(allocator);
        {
            auto borrowed = registry.Resolve<LevelAsset>(access, representative);
            if (!borrowed) {
                return Fail(StageLevelBody, borrowed.Error());
            }

            auto level = borrowed.Value().Get();
            if (!level) {
                return Fail(StageLevelBody, level.Error());
            }

            body = level.Value()->body;
            codec = level.Value()->bodyCodec;
            rawBytes = level.Value()->bodyRawBytes;
            if (auto types = bodyTypes.TryAppend(level.Value()->bodyTypes.View()); !types) {
                return Fail(StageLevelBody, types.Error());
            }

            if (auto subobjects = bodySubobjects.TryAppend(level.Value()->bodySubobjects.View());
                !subobjects) {
                return Fail(StageLevelBody, subobjects.Error());
            }
        }

        // 본문이 없으면 빈 레벨이다(본문 없이 테이블만 있으면 손상).
        if (body.IsEmpty()) {
            if (!bodyTypes.IsEmpty() || !bodySubobjects.IsEmpty()) {
                return Fail(StageLevelBody, ErrorCode::CorruptData);
            }

            return Result<void>::Success();
        }

        const EditorPackageInfo* info = set.Find(AssetId{entry.id});
        if (info == nullptr || info->store == nullptr) {
            return Fail(StageLevelBody, ErrorCode::NotFound);
        }

        auto stored = info->store->ReadBulk(body);
        if (!stored) {
            return Fail(StageLevelBody, stored.Error());
        }

        Array<uint8> scratch(allocator);
        auto bytes =
            DecodeWorldBodyBytes(codec, rawBytes, MaxLevelBodyBytes, stored.Value(), scratch);
        if (!bytes) {
            return Fail(StageLevelBody, bytes.Error());
        }

        Array<InstancedStruct<>> placements(allocator);
        WorldBodyTextInput input;
        input.kind = WorldBodyTextKind::Level;
        input.types = &types;
        input.names = &names;
        input.bytes = bytes.Value();
        input.tables = WorldBodyTables{bodyTypes.View(), bodySubobjects.View()};
        input.binder = binder;
        input.levelPlacements = &placements;
        input.asset = asset;
        input.file = entry.file.View();
        if (auto gathered = GatherWorldBodyTexts(input, out); !gathered) {
            return Fail(StageLevelBody, gathered.Error());
        }

        for (const InstancedStruct<>& element : placements) {
            // 빈 원소는 형을 읽지 못한 배치다 — 그 문구를 빠뜨리지 않게 손상으로 본다.
            if (element.IsEmpty()) {
                return Fail(StagePlacement, ErrorCode::CorruptData);
            }

            const PrefabPlacement* placement = element.Get<PrefabPlacement>();
            if (placement == nullptr) {
                // 지금 엔진의 배치 종류는 PrefabPlacement뿐이다 — 새 종류가 문구를 담으면 여기에
                // 그 모으기를 더한다(조용히 빠뜨리지 않는다).
                Log::Warning(LogPackageTextSource,
                             "Level {Asset} has a placement of type {Type} whose texts are not "
                             "gathered",
                             asset, element.Type().Name());
                continue;
            }

            if (auto gathered = GatherSetAt(StagePlacement, placement->instanceGuid,
                                            placement->prefab.asset, placement->overrides);
                !gathered) {
                return gathered;
            }
        }

        return Result<void>::Success();
    }

    Result<void> GatherPrefab(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle representative) noexcept {
        Allocator& allocator = detail::AssetTextSourceAllocator();
        BulkDataRef body{};
        Array<Guid> nodes(allocator);
        Array<WorldBodyType> bodyTypes(allocator);
        Array<WorldBodySubobject> bodySubobjects(allocator);
        AssetId base{};
        PrefabOverrideSet variant(allocator);
        Array<PrefabPlacement> nested(allocator);
        {
            auto borrowed = registry.Resolve<PrefabAsset>(access, representative);
            if (!borrowed) {
                return Fail(StagePrefabBody, borrowed.Error());
            }

            auto prefab = borrowed.Value().Get();
            if (!prefab) {
                return Fail(StagePrefabBody, prefab.Error());
            }

            const PrefabAsset& value = *prefab.Value();
            body = value.body;
            base = value.base.asset;
            if (auto types = bodyTypes.TryAppend(value.bodyTypes.View()); !types) {
                return Fail(StagePrefabBody, types.Error());
            }

            if (auto subobjects = bodySubobjects.TryAppend(value.bodySubobjects.View());
                !subobjects) {
                return Fail(StagePrefabBody, subobjects.Error());
            }

            if (auto reserved = nodes.TryReserve(value.nodeInfo.Size()); !reserved) {
                return Fail(StagePrefabBody, reserved.Error());
            }

            if (auto reserved = nested.TryReserve(value.nested.Size()); !reserved) {
                return Fail(StageNested, reserved.Error());
            }

            for (const PrefabNodeInfo& node : value.nodeInfo) {
                (void)nodes.TryPushBack(node.node);
            }

            if (auto copied = CopyPrefabOverrideSet(value.overrides, variant); !copied) {
                return Fail(StageVariant, copied.Error());
            }

            for (const PrefabPlacement& placement : value.nested) {
                PrefabPlacement copy(allocator);
                copy.instanceGuid = placement.instanceGuid;
                copy.prefab.asset = placement.prefab.asset;
                if (auto copied = CopyPrefabOverrideSet(placement.overrides, copy.overrides);
                    !copied) {
                    return Fail(StageNested, copied.Error());
                }

                (void)nested.TryPushBack(Move(copy));
            }
        }

        // 본문이 비어도 모으기를 부른다("본문 없이 다른 칸만 있으면 CorruptData" 규칙 — 칸이 모두
        // 빈 prefab만 통과한다). 크기는 읽기 전(기록된 크기)과 읽은 뒤에 모두 본다.
        Span<const uint8> bytes{};
        if (!body.IsEmpty()) {
            if (body.rawBytes > MaxPrefabBodyBytes) {
                return Fail(StagePrefabBody, ErrorCode::CorruptData);
            }

            const EditorPackageInfo* info = set.Find(AssetId{entry.id});
            if (info == nullptr || info->store == nullptr) {
                return Fail(StagePrefabBody, ErrorCode::NotFound);
            }

            auto stored = info->store->ReadBulk(body);
            if (!stored) {
                return Fail(StagePrefabBody, stored.Error());
            }

            if (stored.Value().Size() > MaxPrefabBodyBytes) {
                return Fail(StagePrefabBody, ErrorCode::CorruptData);
            }

            bytes = stored.Value();
        }

        WorldBodyTextInput input;
        input.kind = WorldBodyTextKind::Prefab;
        input.types = &types;
        input.names = &names;
        input.bytes = bytes;
        input.tables = WorldBodyTables{bodyTypes.View(), bodySubobjects.View()};
        input.prefabNodes = nodes.View();
        input.binder = binder;
        input.asset = asset;
        input.file = entry.file.View();
        if (auto gathered = GatherWorldBodyTexts(input, out); !gathered) {
            return Fail(StagePrefabBody, gathered.Error());
        }

        // variant 기준이 없는데 집합이 있으면 저장 계약 위반이다.
        if (base.IsNull() && !IsEmptyPrefabOverrideSet(variant)) {
            return FailSet(StageVariant, PrefabVariantOverrideSite, base, ErrorCode::CorruptData);
        }

        if (!base.IsNull()) {
            if (auto gathered = GatherSet(StageVariant, PrefabVariantOverrideSite, base, variant);
                !gathered) {
                return gathered;
            }
        }

        for (const PrefabPlacement& placement : nested) {
            if (auto gathered = GatherSetAt(StageNested, placement.instanceGuid,
                                            placement.prefab.asset, placement.overrides);
                !gathered) {
                return gathered;
            }
        }

        return Result<void>::Success();
    }

    // 대표 에셋이 본문을 가진 종류인지다(판정 borrow는 여기서 놓는다 — 모으기가 패키지를 연다).
    static Result<PackageBodyKind> Kind(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle representative) noexcept {
        {
            auto level = registry.Resolve<LevelAsset>(access, representative);
            if (level) {
                return Result<PackageBodyKind>::Success(PackageBodyKind::Level);
            }

            if (level.Error() != ErrorCode::TypeMismatch) {
                return Result<PackageBodyKind>::Failure(level.Error());
            }
        }

        auto prefab = registry.Resolve<PrefabAsset>(access, representative);
        if (prefab) {
            return Result<PackageBodyKind>::Success(PackageBodyKind::Prefab);
        }

        if (prefab.Error() != ErrorCode::TypeMismatch) {
            return Result<PackageBodyKind>::Failure(prefab.Error());
        }

        return Result<PackageBodyKind>::Success(PackageBodyKind::None);
    }

    Result<void> Gather() noexcept {
        auto package = set.Open(AssetId{entry.id});
        if (!package) {
            return Fail(StageOpen, package.Error());
        }

        ObjectRegistry& registry = set.Registry();
        const ObjectAccessContext access = set.Access();
        ObjectAccessScope scope(access);
        AssetTextGatherInput input;
        input.registry = &registry;
        input.access = &access;
        input.package = package.Value();
        input.asset = asset;
        input.file = entry.file.View();
        if (auto gathered = GatherAssetTexts(input, out); !gathered) {
            return Fail(StagePackage, gathered.Error());
        }

        auto representative = registry.FindChild(access, package.Value(), StringView());
        if (!representative) {
            return Fail(StageRepresentative, representative.Error());
        }

        auto kind = Kind(registry, access, representative.Value());
        if (!kind) {
            return Fail(StageRepresentative, kind.Error());
        }

        switch (kind.Value()) {
        case PackageBodyKind::Level:
            return GatherLevel(registry, access, representative.Value());
        case PackageBodyKind::Prefab:
            return GatherPrefab(registry, access, representative.Value());
        case PackageBodyKind::None:
            break;
        }

        // 그 밖의 에셋은 패키지 그래프 문구뿐이다.
        return Result<void>::Success();
    }
};

} // namespace

EditorPackageTextSource::EditorPackageTextSource(TypeRegistry& types, NamePool& names,
                                                 const ProjectLayout& layout, AssetService& service,
                                                 const AssetTypeHookTable* hooks) noexcept
    : types_(&types), names_(&names), layout_(&layout), service_(&service),
      binder_(FindLevelScriptRegistryBinder(hooks)), cache_(detail::AssetTextSourceAllocator()) {
    archetypes_.set = &service.Packages();
    archetypes_.cache = &cache_;
    archetypes_.types = &types;
    archetypes_.allocator = &detail::AssetTextSourceAllocator();
}

EditorPackageTextSource::~EditorPackageTextSource() = default;

Result<void> EditorPackageTextSource::ListAssets(TextSyncAssetMount mount, StringView contentFolder,
                                                 Array<TextSyncAssetEntry>& out) noexcept {
    out.Clear();
    auto mapped = PackageSourceMount(mount);
    if (!mapped) {
        return Result<void>::Failure(mapped.Error());
    }

    const AssetMount assetMount = mapped.Value();
    if (!layout_->HasMount(assetMount)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const StringView content = layout_->ContentDirectory(assetMount);
    auto same = SamePackageFolder(content, contentFolder);
    if (!same) {
        return Result<void>::Failure(same.Error());
    }

    if (!same.Value()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const AssetIndex& index = service_->Index();
    bool broken = false;
    for (const AssetIndexDiagnostic& diagnostic : index.Diagnostics()) {
        // 상대(related)가 이 마운트인 진단도 본다(같은 id 진단의 상대는 다른 마운트일 수 있다).
        const bool related = !diagnostic.related.IsEmpty() && diagnostic.relatedMount == assetMount;
        if ((diagnostic.mount != assetMount && !related) ||
            AssetIndexDiagnosticIsWarning(diagnostic)) {
            continue;
        }

        broken = true;
        Log::Error(LogPackageTextSource,
                   "Package {File} under {Mount} could not be indexed ({Code}, {Error}); its texts "
                   "cannot be gathered",
                   diagnostic.fileName.View(), AssetMountName(assetMount),
                   AssetDiagnosticName(diagnostic.code), ErrorCodeName(diagnostic.error));
    }

    Allocator& allocator = detail::AssetTextSourceAllocator();
    Array<const AssetIndexEntry*> entries(allocator);
    if (auto listed = index.ListUnder(AssetMountName(assetMount), true, entries); !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : entries) {
        if (entry->duplicateId || entry->duplicatePath) {
            broken = true;
            Log::Error(LogPackageTextSource,
                       "Asset {Path} ({File}) shares its id or path with another package; its "
                       "texts cannot be gathered",
                       entry->path.View(), entry->fileName.View());
        }
    }

    if (broken) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = out.TryReserve(entries.Size()); !reserved) {
        return reserved;
    }

    for (const AssetIndexEntry* entry : entries) {
        TextSyncAssetEntry row;
        row.id = entry->id.value;
        if (auto path = row.path.TryAppend(entry->path.View()); !path) {
            return path;
        }

        if (auto file = row.file.TryAppend(content); !file) {
            return file;
        }

        if (auto separator = row.file.TryAppend(PackageFileSeparator); !separator) {
            return separator;
        }

        if (auto name = row.file.TryAppend(entry->fileName.View()); !name) {
            return name;
        }

        if (auto pushed = out.TryPushBack(Move(row)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> EditorPackageTextSource::GatherAsset(const TextSyncAssetEntry& entry, StringView asset,
                                                  AssetTextGatherResult& out,
                                                  String& reason) noexcept {
    out.texts.Clear();
    out.codeTexts.Clear();
    reason.Clear();
    EditorPackageSet& set = service_->Packages();
    Allocator& allocator = detail::AssetTextSourceAllocator();
    Array<AssetId> before(allocator);
    if (auto reserved = before.TryReserve(set.Count()); !reserved) {
        SetPackageReason(reason, StageOpen, StringView());
        return reserved;
    }

    for (usize index = 0; index < set.Count(); ++index) {
        (void)before.TryPushBack(set.At(index).id);
    }

    PackageGatherRun run{*types_, *names_, set, cache_, archetypes_, binder_,
                         entry,   asset,   out, {},     {}};
    auto gathered = run.Gather();

    // 이번에 연 패키지의 원형을 캐시에서 지운 뒤 닫는다(닫힌 패키지의 원형을 남기지 않는다).
    for (usize index = 0; index < set.Count(); ++index) {
        const AssetId id = set.At(index).id;
        bool opened = true;
        for (const AssetId& earlier : before) {
            if (earlier == id) {
                opened = false;
                break;
            }
        }

        if (opened) {
            cache_.Forget(id);
        }
    }

    auto closed = set.CloseOpened(before.View());
    if (!gathered) {
        // 모으기 오류를 돌려준다 — 닫기 실패는 열린 채 남는 패키지가 보이게 로그로 남긴다.
        if (!closed) {
            Log::Error(LogPackageTextSource,
                       "Packages opened while gathering the texts of {Asset} could not be closed "
                       "({Error})",
                       asset, ErrorCodeName(closed.Error()));
        }

        // 실패면 반쯤 모은 문구를 남기지 않는다.
        out.texts.Clear();
        out.codeTexts.Clear();
        SetPackageReason(reason, run.stage, run.context.View());
        return gathered;
    }

    if (!closed) {
        out.texts.Clear();
        out.codeTexts.Clear();
        SetPackageReason(reason, StageClose, StringView());
        return closed;
    }

    return Result<void>::Success();
}

} // namespace rocks
