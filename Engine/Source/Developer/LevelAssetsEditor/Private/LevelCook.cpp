#include <AssetCooker/CookBulkSource.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelDiagnostics.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Object/ObjectAccessContext.h>
#include <Config/ConfigContext.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>

#include "LevelComponentCook.h"
#include "LevelEntityOrder.h"
#include "LevelRecode.h"

// LevelAsset 쿠킹 처리기다(Docs/Design/LevelPackage 4.1절 LP4).
namespace rocks {

namespace {

constexpr LogCategory LogLevelCook{"LevelAssets"};

// 편집 본문을 해석하는 쿠커 임시 Registry의 문맥 값이다("LEVLCOOK").
constexpr ContextId LevelCookRegistryContext{0x4c45564c434f4f4bull, 1};

// 에디터 LevelAsset 값 필드와 맞바꿀 쿠킹 값이다. 이동으로 맞바꾸므로 값 되돌리기는 할당하지
// 않는다.
struct LevelCookValues {
    explicit LevelCookValues(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator), soft(allocator), entities(allocator),
          references(allocator), componentData(allocator) {
    }

    BulkDataRef body{};
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    Array<SoftObjectRef<>> soft;
    Array<LevelEntityLevel> entities;
    // assetReferences 대상이다(맞바꾼 뒤에는 에디터 원소).
    Array<ObjectHandle> references;
    uint32 objectCount = 0;
    uint32 actorCount = 0;
    // navigation 데이터(Navigation 5.6절 — 본문과 같은 배치·codec 규칙으로 옮긴다).
    BulkDataRef navigation{};
    WorldBodyCodec navigationCodec = WorldBodyCodec::None;
    uint64 navigationRawBytes = 0;
    // 쿠킹 componentData 행이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절 — 쿠커가 없는
    // 타입의 에디터 행은 싣지 않는다).
    Array<LevelComponentData> componentData;
};

template <class T>
void SwapValue(T& left, T& right) noexcept {
    T held = Move(left);
    left = Move(right);
    right = Move(held);
}

// array의 원소를 targets로 바꾼다. 실패하면 previous로 되돌리기를 시도하고, 그것도 실패하면
// restored를 거짓으로 둔다(배열이 섞인 상태 — 호출자가 크게 알린다).
Result<void> ReplaceReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle asset, ObjectRefArray<Object>& array,
                               Span<const ObjectHandle> targets, Span<const ObjectHandle> previous,
                               bool& restored) noexcept {
    restored = true;
    if (auto cleared = registry.ClearReferences(access, asset, array); !cleared) {
        return cleared;
    }

    for (const ObjectHandle target : targets) {
        if (auto added = registry.AddReference(access, asset, array, target); !added) {
            restored = registry.ClearReferences(access, asset, array).IsOk();
            for (const ObjectHandle old : previous) {
                restored = restored && registry.AddReference(access, asset, array, old).IsOk();
            }

            return added;
        }
    }

    return Result<void>::Success();
}

// asset의 쿠킹 값 필드를 values와 맞바꾼다(할당하지 않는다 — 두 번 부르면 되돌린다).
Result<void> ExchangeLevelValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle asset, LevelCookValues& values) noexcept {
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelAsset& level = *pointer.Value();
    SwapValue(level.body, values.body);
    SwapValue(level.bodyCodec, values.codec);
    SwapValue(level.bodyRawBytes, values.rawBytes);
    SwapValue(level.bodyTypes, values.types);
    SwapValue(level.bodySubobjects, values.subobjects);
    SwapValue(level.softReferences, values.soft);
    SwapValue(level.entityLevels, values.entities);
    SwapValue(level.objectCount, values.objectCount);
    SwapValue(level.actorCount, values.actorCount);
    SwapValue(level.navigationData, values.navigation);
    SwapValue(level.navigationCodec, values.navigationCodec);
    SwapValue(level.navigationRawBytes, values.navigationRawBytes);
    SwapValue(level.componentData, values.componentData);
    return Result<void>::Success();
}

// asset의 assetReferences를 values.references와 맞바꾼다(Registry 참조 API — 옛 원소는
// values.references로, scratch는 두 방향 원소 수만큼 예약해 둔다). 실패하면 배열은 그대로이고,
// 배열 되돌리기까지 실패하면 restored가 거짓이다.
Result<void> ExchangeLevelReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle asset, LevelCookValues& values,
                                     Array<ObjectHandle>& scratch, bool& restored) noexcept {
    restored = true;
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    LevelAsset& level = *pointer.Value();
    scratch.Clear();
    for (usize index = 0; index < level.assetReferences.Size(); ++index) {
        if (auto pushed = scratch.TryPushBack(level.assetReferences[index]); !pushed) {
            return pushed;
        }
    }

    if (auto replaced = ReplaceReferences(registry, access, asset, level.assetReferences,
                                          values.references.View(), scratch.View(), restored);
        !replaced) {
        return replaced;
    }

    SwapValue(values.references, scratch);
    return Result<void>::Success();
}

Result<void> LevelCookFail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                           AssetId related = {}) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->related = related;
    }

    return Result<void>::Failure(error);
}

// entry의 저장 의존에 asset이 있는지다(soft면 Hard·Soft, 아니면 Hard만).
// 쿠킹 경고 하나를 실행 진단에 넣는다(warnings가 없으면 넣지 않는다). 오류: OutOfMemory.
Result<void> PushNavigationWarning(CookContext& context, ErrorCode error) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    warning.error = error;
    return context.warnings->TryPushBack(warning);
}

// 옮길 navigation byte(풀린 것)를 열어 런타임에 버려질 agent를 알린다(Navigation 5.6절 NV5b2):
// 열 수 없음(그 오류), 프로젝트에 없는 agent(NotFound), 지문 다름(Unsupported). 실행 진단의 오류
// 코드가 각 갈래다. 오류: 진단 넣기의 OutOfMemory.
Result<void> WarnUnusableNavigation(Allocator& allocator, CookContext& context,
                                    Span<const uint8> bytes,
                                    Span<const NavAgentFingerprint> expected) noexcept {
    const AssetId level = context.entry != nullptr ? context.entry->id : AssetId{};
    Array<NavUnusableLevelAgent> dropped(allocator);
    if (Result<void> checked = FindUnusableLevelAgents(bytes, expected, dropped); !checked) {
        if (checked.Error() == ErrorCode::OutOfMemory) {
            return checked;
        }

        Log::Warning(LogLevelCook,
                     "Level {Level} navigation data is unusable ({Error}); it is dropped at "
                     "runtime (rebuild and save the level's navigation data)",
                     level.value, ErrorCodeName(checked.Error()));
        return PushNavigationWarning(context, checked.Error());
    }

    for (const NavUnusableLevelAgent& agent : dropped) {
        if (agent.reason == ErrorCode::NotFound) {
            Log::Warning(LogLevelCook,
                         "Level {Level} navigation data has agent '{Agent}' that is not a "
                         "supported agent of the project; it is dropped at runtime",
                         level.value, agent.name.View());
        } else {
            Log::Warning(LogLevelCook,
                         "Level {Level} navigation data (agent '{Agent}') was built with different "
                         "navigation settings; it is dropped at runtime (rebuild and save the "
                         "level's navigation data)",
                         level.value, agent.name.View());
        }

        if (auto pushed = PushNavigationWarning(context, agent.reason); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool HasEditorDependency(const AssetIndexEntry& entry, AssetId asset, bool soft) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.asset == asset &&
            (dependency.kind == PackageDependencyKind::Hard ||
             (soft && dependency.kind == PackageDependencyKind::Soft))) {
            return true;
        }
    }

    return false;
}

// 배치 쿠킹 dispatch의 사용자 값이다.
struct LevelPlacementCookRun {
    CookContext* context = nullptr;
    Span<const LevelPlacementCookerRow> cookers;
};

// 원소마다 그 타입의 쿠커를 부른다(LevelRecodePlacements::cook). 쿠커가 없는 타입은 그대로 두고
// 타입마다 Warning 한 줄이다(16.37.3절 B1).
Result<void> CookLevelPlacements(Array<InstancedStruct<>>& placements, void* user) noexcept {
    LevelPlacementCookRun& run = *static_cast<LevelPlacementCookRun*>(user);
    CookContext& context = *run.context;
    Array<TypeId> unhandled(*context.allocator);
    for (InstancedStruct<>& element : placements) {
        if (element.IsEmpty()) {
            continue;
        }

        const TypeId type = element.Type().Id();
        const LevelPlacementCooker* cooker = nullptr;
        for (const LevelPlacementCookerRow& row : run.cookers) {
            if (row.type == type) {
                cooker = row.cooker;
                break;
            }
        }

        if (cooker == nullptr) {
            bool seen = false;
            for (const TypeId& known : unhandled) {
                seen = seen || known == type;
            }

            if (!seen) {
                if (auto pushed = unhandled.TryPushBack(type); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        // 재인코드는 임시 Registry 접근 scope 안에서 이 dispatch를 부른다. 쿠커는 편집기 Registry
        // (context.registry)를 쓰므로 그 문맥 scope를 연다.
        ObjectAccessScope scope(context.access);
        if (auto cooked = cooker->CookPlacement(context, element); !cooked) {
            return cooked;
        }
    }

    for (const TypeId& type : unhandled) {
        Log::Warning(LogLevelCook,
                     "Level {Level} placements of type {Type} have no placement cooker; they are "
                     "copied as saved and a cooked game may not spawn them",
                     context.entry->id.value, type);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> LevelCookProcessor::AddPlacementCooker(TypeId elementType,
                                                    const LevelPlacementCooker& cooker) noexcept {
    if (elementType == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize at = 0;
    while (at < placementCookers_.Size() && GuidLess(placementCookers_[at].type, elementType)) {
        ++at;
    }

    if (at < placementCookers_.Size() && placementCookers_[at].type == elementType) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return placementCookers_.TryInsert(LevelPlacementCookerRow{elementType, &cooker}, at);
}

Result<void>
LevelCookProcessor::AddComponentDataCooker(TypeId nodeType,
                                           const LevelComponentDataCooker& cooker) noexcept {
    if (nodeType == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    usize at = 0;
    while (at < componentCookers_.Size() && GuidLess(componentCookers_[at].type, nodeType)) {
        ++at;
    }

    if (at < componentCookers_.Size() && componentCookers_[at].type == nodeType) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return componentCookers_.TryInsert(LevelComponentDataCookerRow{nodeType, &cooker}, at);
}

CookDependencyRule LevelCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry& entry, const TargetProfile& profile,
    const PackageDependencyEntry& dependency) const noexcept {
    (void)profile;
    if (dependency.kind != PackageDependencyKind::Soft) {
        return CookDependencyRule::Default;
    }

    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != LevelLightingDataTagKey) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (id && id.Value() == dependency.asset) {
            return CookDependencyRule::Follow;
        }
    }

    return CookDependencyRule::Default;
}

Result<void> LevelCookProcessor::Cook(CookContext& context) const noexcept {
    if (context.allocator == nullptr || context.registry == nullptr || context.entry == nullptr ||
        context.index == nullptr || context.hooks == nullptr || context.dependencies == nullptr ||
        context.bulkSource == nullptr) {
        return LevelCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext access = context.access;
    auto representative = registry.FindChild(access, context.package, StringView());
    if (!representative) {
        return LevelCookFail(context, AssetDiagnosticCode::None, representative.Error());
    }

    const ObjectHandle asset = representative.Value();
    // 에디터 값을 읽는다: 본문 ref·표, 다른 Level 행, 참조 배열 크기.
    LevelCookValues values(allocator);
    Array<LevelEntityLevel> editorEntities(allocator);
    BulkDataRef editorBody{};
    WorldBodyCodec editorCodec = WorldBodyCodec::None;
    uint64 editorRawBytes = 0;
    BulkDataRef editorNavigation{};
    WorldBodyCodec editorNavigationCodec = WorldBodyCodec::None;
    uint64 editorNavigationRawBytes = 0;
    usize editorReferences = 0;
    Array<LevelComponentData> editorComponents(allocator);
    {
        auto borrowed = registry.Resolve<LevelAsset>(access, asset);
        if (!borrowed) {
            return LevelCookFail(context,
                                 borrowed.Error() == ErrorCode::TypeMismatch
                                     ? AssetDiagnosticCode::TypeMismatch
                                     : AssetDiagnosticCode::None,
                                 borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return LevelCookFail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        const LevelAsset& level = *pointer.Value();
        editorBody = level.body;
        editorCodec = level.bodyCodec;
        editorRawBytes = level.bodyRawBytes;
        editorNavigation = level.navigationData;
        editorNavigationCodec = level.navigationCodec;
        editorNavigationRawBytes = level.navigationRawBytes;
        editorReferences = level.assetReferences.Size();
        // 에디터 componentData 행(native 편집 데이터)은 쿠커가 쿠킹 byte로
        // 바꾼다(07-ComponentData.ko.md 7.4절 — 표 사본을 두고 아래에서 읽는다).
        if (auto copied =
                level_detail::CopyLevelComponentRows(level.componentData.View(), editorComponents);
            !copied) {
            return LevelCookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

        for (const WorldBodyType& row : level.bodyTypes) {
            if (auto pushed = values.types.TryPushBack(row); !pushed) {
                return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        for (const WorldBodySubobject& row : level.bodySubobjects) {
            if (auto pushed = values.subobjects.TryPushBack(row); !pushed) {
                return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        for (const LevelEntityLevel& row : level.entityLevels) {
            LevelEntityLevel copy(allocator);
            copy.entity = row.entity;
            if (auto assigned = copy.level.TryAssign(row.level); !assigned) {
                return LevelCookFail(context, AssetDiagnosticCode::None, assigned.Error());
            }

            if (auto pushed = editorEntities.TryPushBack(Move(copy)); !pushed) {
                return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    // componentData 에디터 행(07-ComponentData.ko.md 7.4절 순서 1): 쿠커가 하나도 없으면 읽지 않고
    // 형마다 Info로 뺀다. 있으면 에디터 본문을 읽기 전에 모두 읽어 푼다(bulk 읽기 span은 다음
    // 읽기까지만 유효하다 — 본문 span을 해석이 끝날 때까지 쓴다).
    const bool cookComponents = !componentCookers_.IsEmpty();
    level_detail::LevelComponentCookState components(allocator, context, componentCookers_.View());
    if (!cookComponents) {
        level_detail::NoteUncookedLevelComponentTypes(context, editorComponents.View());
    } else if (auto read =
                   level_detail::ReadLevelComponentCookRows(components, editorComponents.View());
               !read) {
        return read;
    }

    auto editorStored = context.bulkSource->ReadBulk(editorBody);
    if (!editorStored) {
        return LevelCookFail(context, AssetDiagnosticCode::CorruptPackage, editorStored.Error());
    }

    Array<uint8> editorScratch(allocator);
    auto editorBytes = DecodeWorldBodyBytes(editorCodec, editorRawBytes, MaxLevelBodyBytes,
                                            editorStored.Value(), editorScratch);
    if (!editorBytes) {
        return LevelCookFail(context, AssetDiagnosticCode::CorruptPackage, editorBytes.Error());
    }

    // 에디터 본문 해석 → EditorOnly 클래스 객체 빼기(RecodeBody 안 — World Strip) → 배치 쿠커 →
    // Cooked 인코딩 → 고친 배치 원소 payload 안 Soft 값·Entity 값 모으기(16.37.3절 B2, Entity 값은
    // 남길 entityLevels 행 — 31-GroupDuplicate.ko.md 16.39.2절 PA1f3c4) → componentData 행 쿠킹
    // (07-ComponentData.ko.md 7.4절 — 임시 Registry의 실린 노드).
    LevelBodyEncodeResult cooked(allocator);
    Array<Guid> placementEntities(allocator);
    {
        Array<SoftObjectRef<>> placementSoft(allocator);
        LevelPlacementCookRun run{&context, placementCookers_.View()};
        level_detail::LevelRecodePlacements placements;
        placements.cook = &CookLevelPlacements;
        placements.user = &run;
        placements.hooks = context.hooks;
        placements.softValues = &placementSoft;
        placements.entityValues = &placementEntities;
        level_detail::LevelRecodeComponentData componentData;
        componentData.locate = &level_detail::LocateLevelComponentRows;
        componentData.cook = &level_detail::CookLevelComponentRows;
        componentData.user = &components;
        level_detail::LevelRecodeReport report;
        auto recoded = level_detail::RecodeLevelBodyCooked(
            allocator, registry, context.entry->id, editorBytes.Value(),
            WorldBodyTables{values.types.View(), values.subobjects.View()},
            LevelCookRegistryContext, "cooking", cooked, report, &placements, nullptr,
            cookComponents ? &componentData : nullptr,
            FindLevelScriptRegistryBinder(context.hooks));
        if (!recoded) {
            // 배치 쿠커가 둔 진단은 그대로 둔다(본문 진단이 없을 때).
            if (report.code == AssetDiagnosticCode::None && context.failure != nullptr &&
                context.failure->error != ErrorCode::None) {
                return Result<void>::Failure(recoded.Error());
            }

            auto failed = LevelCookFail(context, report.code, recoded.Error());
            if (report.violations != 0 && context.failure != nullptr) {
                context.failure->detail = report.violations;
            }

            return failed;
        }

        // 배치 payload 안 Soft 값은 본문 Soft 쓰임과 같은 정렬·병합 규칙으로 합친다(저장 N4와 같다
        // — Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절).
        if (auto merged = AddWorldBodyPlainSoftUses(placementSoft.View(), cooked.softUses);
            !merged) {
            return LevelCookFail(context, AssetDiagnosticCode::None, merged.Error());
        }
    }

    // 본문 Soft 쓰임을 쿠킹 색인으로 다시 분류한다(2.4절 — 저장과 같은 규칙).
    Array<WorldBodyReferenceRow> rows(allocator);
    {
        AssetDiagnostic classified;
        if (auto done = ClassifyWorldBodyReferences(
                allocator, *context.index, cooked.softUses.View(),
                LevelReferenceRules(context.entry->id), rows, &classified);
            !done) {
            return LevelCookFail(context, classified.code, done.Error(), classified.related);
        }
    }

    for (const WorldBodyReferenceRow& row : rows) {
        if (row.issue == WorldBodyReferenceIssue::Missing) {
            Log::Warning(LogLevelCook,
                         "Level {Level} references asset {Target} that is not in the cook index; "
                         "it is left out of the dependencies",
                         context.entry != nullptr ? context.entry->id.value : Guid{},
                         row.value.asset.value);
            if (context.warnings != nullptr) {
                CookDiagnostic warning;
                warning.code = AssetDiagnosticCode::MissingDependency;
                warning.warning = true;
                warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
                warning.related = row.value.asset;
                if (auto pushed = context.warnings->TryPushBack(warning); !pushed) {
                    return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            continue;
        }

        if (row.kind != WorldBodyReferenceKind::Hard && row.kind != WorldBodyReferenceKind::Soft) {
            continue;
        }

        // 쿠킹 의존은 저장한 의존의 부분집합이다(LP4d — 쿠커 걷기·cookKey는 색인만 본다).
        if (!HasEditorDependency(*context.entry, row.value.asset,
                                 row.kind == WorldBodyReferenceKind::Soft)) {
            Log::Error(LogLevelCook,
                       "Level {Level} uses asset {Target} that its saved dependency list does not "
                       "contain; resave the level to refresh its dependencies before cooking",
                       context.entry->id.value, row.value.asset.value);
            return LevelCookFail(context, AssetDiagnosticCode::MissingDependency,
                                 ErrorCode::NotFound, row.value.asset);
        }

        if (row.kind == WorldBodyReferenceKind::Soft) {
            SoftObjectRef<> value(allocator);
            if (auto assigned = value.TryAssign(row.value); !assigned) {
                return LevelCookFail(context, AssetDiagnosticCode::None, assigned.Error());
            }

            if (auto pushed = values.soft.TryPushBack(Move(value)); !pushed) {
                return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }

            continue;
        }

        // Hard 대상은 쿠커가 연 의존 패키지의 객체다(쿠킹 패키지에 import로 쓰인다).
        AssetDiagnostic opened;
        auto package = context.dependencies->Open(row.value.asset, &opened);
        if (!package) {
            return LevelCookFail(context, opened.code, package.Error(), row.value.asset);
        }

        auto target =
            row.value.objectPath.ByteCount() == 0
                ? registry.FindChild(access, package.Value(), StringView())
                : registry.FindObject(access, package.Value(), row.value.objectPath.View());
        if (!target) {
            return LevelCookFail(context, AssetDiagnosticCode::MissingDependency, target.Error(),
                                 row.value.asset);
        }

        if (auto pushed = values.references.TryPushBack(target.Value()); !pushed) {
            return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 저장 태그로 선언한 파생 에셋도 레벨이 참조한다(Docs/Design/AssetSystem 23.5절). 그래야 레벨과
    // 함께 로드되고 레벨이 있는 동안 메모리에 남는다. 값 본문에는 그 id가 없다.
    for (AssetId derived : context.derivedAssets) {
        AssetDiagnostic opened;
        auto package = context.dependencies->Open(derived, &opened);
        if (!package) {
            return LevelCookFail(context, opened.code, package.Error(), derived);
        }

        auto target = registry.FindChild(access, package.Value(), StringView());
        if (!target) {
            return LevelCookFail(context, AssetDiagnosticCode::MissingDependency, target.Error(),
                                 derived);
        }

        if (auto pushed = values.references.TryPushBack(target.Value()); !pushed) {
            return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    // 다른 Level 행은 Cooked 본문이나 쿠킹한 배치 payload에 남은 값만 둔다(저장이 다른 Level 값에만
    // 행을 만들었으므로 같은 Level 판정은 다시 하지 않는다).
    algo::Sort(placementEntities.View(), &level_entity_order::Less);
    for (LevelEntityLevel& row : editorEntities) {
        if (level_entity_order::Contains(cooked.crossLevelEntities.View(), row.entity) ||
            level_entity_order::Contains(placementEntities.View(), row.entity)) {
            if (auto pushed = values.entities.TryPushBack(Move(row)); !pushed) {
                return LevelCookFail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }
    }

    // Cooked 본문은 sidecar 배치다(sidecar 출력이 없으면 쓰기가 패키지 안으로 돌린다 — 3.4절).
    // sidecar 항목은 압축이 없으므로 프로필 bulkCodec이 Zstd면 본문 자체를 압축한다(2.6절 본문
    // codec — 패키지 안 배치는 패키지 bulk codec이 맡는다).
    const bool packBulk = context.sidecar != nullptr && context.profile != nullptr &&
                          context.profile->bulkCodec == CookBulkCodec::Zstd;
    Array<uint8> packed(allocator);
    Span<const uint8> stored = cooked.bytes.View();
    if (packBulk) {
        if (auto compressed =
                CompressWorldBodyBytes(cooked.bytes.View(), MaxLevelBodyBytes, packed);
            !compressed) {
            return LevelCookFail(context, AssetDiagnosticCode::None, compressed.Error());
        }

        stored = packed.View();
        values.codec = WorldBodyCodec::Zstd;
        values.rawBytes = cooked.bytes.Size();
    }

    CookChainedBulkSource bulk(allocator, context.bulkSource);
    auto body = bulk.Add(stored, PackageBulkPlacement::Sidecar);
    if (!body) {
        return LevelCookFail(context, AssetDiagnosticCode::None, body.Error());
    }

    // navigation 데이터는 다시 짓지 않고 byte를 옮긴다(Navigation 5.6절 — 배치·codec은 본문 규칙).
    // 읽거나 옮기지 못하면 Warning을 내고 데이터 없이 쿠킹한다(navmesh 때문에 레벨을 막지 않는다).
    Array<uint8> navigationScratch(allocator);
    Array<uint8> navigationPacked(allocator);
    if (!editorNavigation.IsEmpty()) {
        ErrorCode navigationError = ErrorCode::None;
        auto navigationStored = context.bulkSource->ReadBulk(editorNavigation);
        Result<Span<const uint8>> navigationBytes =
            navigationStored ? DecodeWorldBodyBytes(editorNavigationCodec, editorNavigationRawBytes,
                                                    MaxLevelBodyBytes, navigationStored.Value(),
                                                    navigationScratch)
                             : Result<Span<const uint8>>::Failure(navigationStored.Error());
        if (!navigationBytes) {
            navigationError = navigationBytes.Error();
        } else {
            // 런타임에 버려질 데이터를 알린다(byte는 그대로 옮긴다 — 쿠킹은 다시 짓지 않는다).
            if (navigationChecked_) {
                if (auto warned = WarnUnusableNavigation(
                        allocator, context, navigationBytes.Value(), navigation_.View());
                    !warned) {
                    return LevelCookFail(context, AssetDiagnosticCode::None, warned.Error());
                }
            } else {
                Log::Debug(LogLevelCook,
                           "Level {Level} navigation data is not checked against the project "
                           "navigation settings (ConfigureLevelCookNavigation was not called)",
                           context.entry->id.value);
            }

            // 풀지 않은 에디터 byte는 원본 저장소의 span이다(다음 읽기까지만 유효 —
            // PackageBulkSource 계약). bulk.Add가 쓰기 끝까지 빌리므로 사본으로 둔다.
            Span<const uint8> navigationOut = navigationBytes.Value();
            if (!packBulk && navigationOut.Data() != navigationScratch.Data()) {
                navigationScratch.Clear();
                if (!navigationScratch.TryAppend(navigationOut)) {
                    return LevelCookFail(context, AssetDiagnosticCode::None,
                                         ErrorCode::OutOfMemory);
                }

                navigationOut = navigationScratch.View();
            }

            WorldBodyCodec navigationCodec = WorldBodyCodec::None;
            uint64 navigationRaw = 0;
            if (packBulk) {
                if (auto compressed =
                        CompressWorldBodyBytes(navigationOut, MaxLevelBodyBytes, navigationPacked);
                    !compressed) {
                    navigationError = compressed.Error();
                } else {
                    navigationRaw = navigationOut.Size();
                    navigationOut = navigationPacked.View();
                    navigationCodec = WorldBodyCodec::Zstd;
                }
            }

            if (navigationError == ErrorCode::None) {
                auto added = bulk.Add(navigationOut, PackageBulkPlacement::Sidecar);
                if (added) {
                    values.navigation = added.Value();
                    values.navigationCodec = navigationCodec;
                    values.navigationRawBytes = navigationRaw;
                } else {
                    navigationError = added.Error();
                }
            }
        }

        if (navigationError != ErrorCode::None) {
            Log::Warning(LogLevelCook,
                         "Level {Level} navigation data could not be cooked ({Error}); the level "
                         "is cooked without navigation data",
                         context.entry->id.value, ErrorCodeName(navigationError));
        }
    }

    // 쿠킹 componentData 행은 본문과 같은 배치·codec 규칙이다(07-ComponentData.ko.md 7.4절 순서 5).
    if (auto placed =
            level_detail::PlaceLevelComponentRows(components, packBulk, bulk, values.componentData);
        !placed) {
        return placed;
    }

    values.types.Clear();
    values.subobjects.Clear();
    SwapValue(values.types, cooked.description.types);
    SwapValue(values.subobjects, cooked.description.subobjects);
    values.body = body.Value();
    values.objectCount = cooked.description.objectCount;
    values.actorCount = cooked.actorCount;

    // 쿠킹 값으로 바꾸고 쓴 뒤, 성공·실패 모두 에디터 값을 되돌린다. scratch는 두 방향 원소 수를
    // 미리 예약한다(되돌리기가 할당하지 않게).
    Array<ObjectHandle> scratch(allocator);
    const usize scratchSize =
        editorReferences > values.references.Size() ? editorReferences : values.references.Size();
    if (auto reserved = scratch.TryReserve(scratchSize); !reserved) {
        return LevelCookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    {
        bool intact = true;
        if (auto exchanged =
                ExchangeLevelReferences(registry, access, asset, values, scratch, intact);
            !exchanged) {
            if (!intact) {
                Log::Error(LogLevelCook,
                           "Level {Level} cook could not restore the editor asset references after "
                           "a failed swap ({Error}); the open editor package is no longer valid",
                           context.entry->id.value, ErrorCodeName(exchanged.Error()));
            }

            return LevelCookFail(context, AssetDiagnosticCode::None, exchanged.Error());
        }

        // 값 맞바꾸기는 할당하지 않는다(실패는 조회뿐 — 그때 참조를 되돌린다).
        if (auto exchanged = ExchangeLevelValues(registry, access, asset, values); !exchanged) {
            (void)ExchangeLevelReferences(registry, access, asset, values, scratch, intact);
            return LevelCookFail(context, AssetDiagnosticCode::None, exchanged.Error());
        }
    }

    ErrorCode writeError = ErrorCode::None;
    {
        PackageBulkSource* editorSource = context.bulkSource;
        context.bulkSource = &bulk;
        if (auto written = WriteCookedPackage(context, 0); !written) {
            writeError = written.Error();
        }

        context.bulkSource = editorSource;
    }

    // 되돌리기(성공·실패 모두): 값을 먼저(할당 없음), 참조를 다음에. 되돌리기 실패는 쓰기
    // 오류보다 앞세워 크게 알린다(에디터 객체가 쿠킹 값을 쥔 채 남는다).
    bool intact = true;
    Result<void> restored = ExchangeLevelValues(registry, access, asset, values);
    if (restored) {
        restored = ExchangeLevelReferences(registry, access, asset, values, scratch, intact);
    }

    if (!restored) {
        Log::Error(LogLevelCook,
                   "Level {Level} cook could not restore the editor asset after writing ({Error}); "
                   "the open editor package now holds cooked values and must be closed without "
                   "saving",
                   context.entry->id.value, ErrorCodeName(restored.Error()));
        return LevelCookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    if (writeError != ErrorCode::None) {
        return Result<void>::Failure(writeError);
    }

    // 미적중 행 너겟은 쿠킹 패키지를 다 쓴 뒤 byte를 옮겨 넣는다(07-ComponentData.ko.md 7.5절).
    return level_detail::StoreLevelComponentNuggets(components);
}

Result<bool> LevelCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry,
                                                 const AssetIndex& index) const noexcept {
    if (types_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<TypeId> bodyTypes(*allocator_);
    auto invalid = AppendWorldBodyTagTypes(entry, LevelBodyTypeTagKey, bodyTypes);
    if (!invalid) {
        return Result<bool>::Failure(invalid.Error());
    }

    if (auto written = rows_.Write(writer, bodyTypes); !written) {
        return Result<bool>::Failure(written.Error());
    }

    writer.WriteU32(invalid.Value());
    // 배치 쿠커 입력(16.37.3절 B5 — TypeId 순).
    writer.WriteU32(static_cast<uint32>(placementCookers_.Size()));
    for (const LevelPlacementCookerRow& row : placementCookers_) {
        writer.WriteGuid(row.type);
        if (auto written = row.cooker->WritePlacementKey(writer, entry, index); !written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    // componentData 쿠커 입력(07-ComponentData.ko.md 7.4절 — TypeId 순).
    writer.WriteU32(static_cast<uint32>(componentCookers_.Size()));
    for (const LevelComponentDataCookerRow& row : componentCookers_) {
        writer.WriteGuid(row.type);
        if (auto written = row.cooker->WriteLevelKey(writer, entry, index); !written) {
            return Result<bool>::Failure(written.Error());
        }
    }

    // Sparks 클래스 입력(03-SaveLoad.ko.md 3.7절 LP8a): 본문 형마다 공급이 쓴 byte의 digest다.
    // Sparks 클래스가 하나라도 있을 때만 목록을 쓴다(없으면 공급이 없을 때와 같은 키). 길이 표지
    // 없이 빠질 수 있는 구간이라 늘 키의 마지막이다(뒤에 입력을 더하면 framing이 필요하다).
    if (scriptClassKeys_ != nullptr) {
        Array<ContentHash> classKeys(*allocator_);
        Array<TypeId> classTypes(*allocator_);
        for (const TypeId& type : bodyTypes) {
            NuggetKeyWriter part;
            auto scripted = scriptClassKeys_->WriteClassKey(part, type);
            if (!scripted) {
                return Result<bool>::Failure(scripted.Error());
            }

            if (!scripted.Value()) {
                continue;
            }

            auto digest = part.Finish();
            if (!digest) {
                return Result<bool>::Failure(digest.Error());
            }

            if (auto pushed = classTypes.TryPushBack(type); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            if (auto pushed = classKeys.TryPushBack(digest.Value()); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        if (!classTypes.IsEmpty()) {
            writer.WriteList(classTypes.Size());
            for (usize at = 0; at < classTypes.Size(); ++at) {
                writer.WriteGuid(classTypes[at]);
                writer.WriteDigest(classKeys[at]);
            }
        }
    }

    return Result<bool>::Success(true);
}

Result<void> ConfigureLevelCookNavigation(LevelCookProcessor& processor,
                                          const config::ConfigContext* settings) noexcept {
    if (settings == nullptr) {
        Log::Error(LogLevelCook, "The host settings did not boot; level navigation data cannot be "
                                 "checked against the project navigation settings");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const void* found = settings->FindSettings(GeneratedType<NavigationSettings>::Id());
    if (found == nullptr) {
        Log::Error(LogLevelCook,
                   "The navigation settings are not registered in the host settings; level "
                   "navigation data cannot be checked against the project navigation settings");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    NamePool* names = settings->Names();
    if (names == nullptr) {
        Log::Error(LogLevelCook, "The host settings have no name pool; level navigation data "
                                 "cannot be checked against the project navigation settings");
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<NavAgentFingerprint> expected(*processor.allocator_);
    if (auto made = NavSettingsFingerprints(static_cast<const NavigationSettings*>(found), *names,
                                            expected);
        !made) {
        Log::Error(LogLevelCook,
                   "The project navigation agent fingerprints could not be computed ({Error})",
                   ErrorCodeName(made.Error()));
        return made;
    }

    processor.SetNavigationFingerprints(Move(expected));
    return Result<void>::Success();
}

Result<void> RegisterLevelCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelCookProcessor& processor = *static_cast<LevelCookProcessor*>(state);
    if (auto registered = table.Register(GeneratedType<LevelAsset>::Id(), processor); !registered) {
        return registered;
    }

    if (processor.types_ != &table.Types()) {
        processor.types_ = &table.Types();
        processor.rows_.Bind(processor.types_);
    }

    return Result<void>::Success();
}

} // namespace rocks
