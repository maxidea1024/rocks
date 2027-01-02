#include <AssetCooker/CookBulkSource.h>
#include <Base/Compiler.h>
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
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <WorldBodyEditor/WorldBodyClassUses.h>

#include "LevelComponentCook.h"
#include "LevelContentHash.h"
#include "LevelCookParts.h"
#include "LevelDerivedAssetCook.h"
#include "LevelEmbedCook.h"
#include "LevelHlodCook.h"
#include "LevelHlodLevels.h"
#include "LevelEmbeddedLevels.h"
#include "LevelInstanceBounds.h"
#include "LevelLightingCook.h"
#include "LevelNavigationCook.h"
#include "LevelEntityOrder.h"
#include "LevelPlacementCook.h"
#include "LevelRecode.h"
#include "LevelStreamingCook.h"
#include "StreamingCellTableBuilder.h"

// LevelAsset 쿠킹 처리기다(Docs/Design/LevelPackage 4.1절 LP4).
namespace rocks {

namespace {

using level_detail::LevelCookFail;
using level_detail::PushLevelCookWarning;

constexpr LogCategory LogLevelCook{"LevelAssets"};

// 편집 본문을 해석하는 쿠커 임시 Registry의 문맥 값이다("LEVLCOOK").
constexpr ContextId LevelCookRegistryContext{0x4c45564c434f4f4bull, 1};

// 에디터 LevelAsset 값 필드와 맞바꿀 쿠킹 값이다. 이동으로 맞바꾸므로 값 되돌리기는 할당하지
// 않는다.
struct LevelCookValues {
    explicit LevelCookValues(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator), soft(allocator), entities(allocator),
          references(allocator), componentData(allocator), cells(allocator), cellTable(allocator),
          layerTypes(allocator), hlodGrids(allocator), lightingData(allocator), lighting(allocator),
          hlodData(allocator) {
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
    // 스트리밍 셀이다(Docs/Design/WorldStreaming 3.6절). 쿠킹 단계들이 채우고 마지막에 cellTable로
    // 바꾼다. 그 뒤에는 쓰지 않는다.
    Array<StreamingCellRecord> cells;
    // 쿠킹 패키지에 싣는 셀 표다(3.12절).
    StreamingCellTable cellTable;
    // 맵 층마다의 종류다.
    Array<WorldLayerType> layerTypes;
    // HLOD 셀의 격자다(Docs/Design/Hlod 5.3절).
    Array<StreamingGrid> hlodGrids;
    // 조명 자료 참조다. 스트리밍 레벨이면 비우고 lighting에 나눠 싣는다(Docs/Design/Ignis
    // 14.17.4절).
    SoftObjectRef<LevelLightingData> lightingData;
    level_detail::LevelMainLighting lighting;
    // HLOD 자료 참조다. 늘 비운다(Docs/Design/Hlod 2.4절).
    SoftObjectRef<LevelHlodData> hlodData;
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
    SwapValue(level.streamingCells, values.cellTable);
    SwapValue(level.streamingLayerTypes, values.layerTypes);
    SwapValue(level.hlodStreamingGrids, values.hlodGrids);
    SwapValue(level.lightingData, values.lightingData);
    SwapValue(level.lightingPart, values.lighting.part.data);
    SwapValue(level.lightingCodec, values.lighting.part.codec);
    SwapValue(level.lightingRawBytes, values.lighting.part.rawBytes);
    SwapValue(level.lightingTextures, values.lighting.textures);
    SwapValue(level.lightingBulk, values.lighting.bulk);
    SwapValue(level.hlodData, values.hlodData);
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
    if (dependency.kind != PackageDependencyKind::Soft) {
        return CookDependencyRule::Default;
    }

    for (const PackageTag& tag : entry.tags) {
        // HLOD 자료는 쿠킹 패키지로 나가지 않는다. 스트리밍 레벨의 클라이언트 쿠킹은 자료를 자기
        // 셀로 옮기므로 그 너머의 메시와 머티리얼만 대상이다(Docs/Design/Hlod 5.5절).
        if (tag.key.View() == LevelHlodDataTagKey) {
            auto hlod = AssetId::TryParse(tag.value.View());
            if (hlod && hlod.Value() == dependency.asset) {
                return level_detail::ProfileCooksHlod(&profile) &&
                               level_detail::ReadsHlodData(entry, dependency.asset)
                           ? CookDependencyRule::Through
                           : CookDependencyRule::Skip;
            }

            continue;
        }

        // 굽는 레벨은 스트리밍 레벨이 아닌 바깥 레벨에서도 따라간다: 그 레벨이 다시 스트리밍 레벨에
        // 구워질 수 있고, 그때 안쪽 레벨의 에셋이 대상에 있어야
        // 한다(Docs/Design/WorldStreaming 3.8절 7). 따로 읽는 레벨은 실행 때 자기 쿠킹 패키지가
        // 있어야 한다(3.10절).
        if (tag.key.View() != LevelLightingDataTagKey &&
            tag.key.View() != LevelEmbeddedLevelTagKey &&
            tag.key.View() != LevelStandaloneLevelTagKey) {
            continue;
        }

        auto id = AssetId::TryParse(tag.value.View());
        if (!id || !(id.Value() == dependency.asset)) {
            continue;
        }

        // 스트리밍 레벨은 조명 자료를 자기 패키지에 나눠 싣는다. 자료 패키지는 필요 없고 자료가
        // 쓰는 텍스처만 대상이다(Docs/Design/Ignis 14.17.4절).
        const bool isLighting = tag.key.View() == LevelLightingDataTagKey;
        return isLighting && level_detail::IsStreamingLevelEntry(entry)
                   ? CookDependencyRule::Through
                   : CookDependencyRule::Follow;
    }

    return CookDependencyRule::Default;
}

Result<void> LevelCookProcessor::AppendCookDependencies(const AssetIndexEntry& entry,
                                                        Array<AssetId>& out) const noexcept {
    if (scriptClasses_ == nullptr) {
        return Result<void>::Success();
    }

    // 해석하지 못한 태그 값은 여기서 보지 않는다(cookKey가 그 수를 담고 본문 해석이 판정한다).
    Array<TypeId> bodyTypes(out.GetAllocator());
    if (auto listed = AppendTypeTags(entry, LevelBodyTypeTagKey, bodyTypes); !listed) {
        return Result<void>::Failure(listed.Error());
    }

    for (const TypeId& type : bodyTypes) {
        if (auto appended = scriptClasses_->AppendClassAssets(type, out); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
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
    level_detail::LevelCookBody editorNavigation;
    bool navigationOutdated = false;
    AssetId editorLighting;
    AssetId editorHlod;
    usize editorReferences = 0;
    Array<LevelComponentData> editorComponents(allocator);
    level_detail::LevelStreamingCookState streaming(allocator, context);
    Array<LevelInstanceRow> editorEmbedded(allocator);
    Array<LevelInstanceRow> editorStandalone(allocator);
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
        editorNavigation.data = level.navigationData;
        editorNavigation.codec = level.navigationCodec;
        editorNavigation.rawBytes = level.navigationRawBytes;
        editorReferences = level.assetReferences.Size();
        // 에디터 componentData 행(native 편집 데이터)은 쿠커가 쿠킹 byte로
        // 바꾼다(07-ComponentData.ko.md 7.4절 — 표 사본을 두고 아래에서 읽는다).
        if (auto copied =
                level_detail::CopyLevelComponentRows(level.componentData.View(), editorComponents);
            !copied) {
            return LevelCookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

        streaming.enabled = level.streaming;
        streaming.scripts = scriptClasses_;
        if (level.streaming) {
            editorLighting = level.lightingData.asset;
            editorHlod = level.hlodData.asset;
        } else if (auto copied = values.lightingData.TryAssign(level.lightingData); !copied) {
            return LevelCookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

#if ROCKS_WITH_EDITOR_DATA
        navigationOutdated = level.navigationOutdated;
        if (level.streaming) {
            if (auto copied = CopyStreamingDescriptors(level.streamingDescriptors.View(),
                                                       streaming.descriptors);
                !copied) {
                return LevelCookFail(context, AssetDiagnosticCode::None, copied.Error());
            }
        }

        if (auto copied = editorEmbedded.TryAppend(level.embeddedLevels.View()); !copied) {
            return LevelCookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

        if (auto copied = editorStandalone.TryAppend(level.standaloneLevels.View()); !copied) {
            return LevelCookFail(context, AssetDiagnosticCode::None, copied.Error());
        }
#endif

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

    // 따로 읽는 레벨 인스턴스의 행 상자를 안쪽 레벨의 크기로 바꾼다(Docs/Design/WorldStreaming
    // 3.10절).
    level_detail::LevelInstanceBounds instanceBounds(allocator, context);
    if (streaming.enabled) {
        if (auto widened = instanceBounds.Widen(context.entry->id, editorStandalone.View(),
                                                streaming.descriptors.View());
            !widened) {
            return widened;
        }
    }

    // 스트리밍 레벨이면 레벨 인스턴스의 안쪽 레벨을 셀에 굽는다(Docs/Design/WorldStreaming 3.8절).
    level_detail::LevelEmbedCookState embedding(allocator, context, streaming, components,
                                                editorEntities);
    embedding.cookComponents = cookComponents;
    embedding.placementCookers = placementCookers_.View();
    embedding.embedded = Move(editorEmbedded);
    embedding.standalone = Move(editorStandalone);
    embedding.bounds = &instanceBounds;
    level_detail::LevelHlodCookState hlod(allocator, embedding);
    hlod.failOnStale = failOnStaleHlod_;
    if (auto read = level_detail::ReadLevelHlod(hlod, editorHlod); !read) {
        return read;
    }

    // 셀 나누기가 navigation tile도 나누므로 본문보다 먼저 읽는다(Docs/Design/Navigation 8.4절).
    level_detail::LevelNavigationCook navigation(context);
    if (auto read = navigation.Read(editorNavigation, navigationChecked_ ? &navigation_ : nullptr);
        !read) {
        return read;
    }

    if (navigationOutdated) {
        if (auto warned = navigation.WarnOutdated(); !warned) {
            return LevelCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    streaming.navigation.SetSource(navigation.Bytes());
    level_detail::LevelLightingCook lighting(context);
    if (!editorLighting.IsNull()) {
        if (auto read = lighting.Read(editorLighting, streaming); !read) {
            return read;
        }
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
    // 주 본문의 배치가 만들 수 있는 타입이다(Sparks 공급이 있거나 실행기가 본문 타입을 볼 때만
    // 모은다).
    Array<TypeId> placementTypes(allocator);
    // 셀 본문이다(셀 번호 순 — 쿠킹 패키지를 다 쓸 때까지 bulk가 byte를 빌린다).
    Array<level_detail::LevelRecodePart> parts(allocator);
    level_detail::LevelBodyDerivedAssets derivedAssets(allocator, context);
    {
        Array<WorldBodySoftUse> placementSoft(allocator);
        level_detail::LevelPlacementCookRun run;
        run.context = &context;
        run.cookers = placementCookers_.View();
        run.countStale = streaming.enabled;
        level_detail::LevelRecodePlacements placements;
        placements.cook = &level_detail::CookLevelPlacements;
        placements.user = &run;
        placements.hooks = context.hooks;
        placements.softUses = &placementSoft;
        placements.entityValues = &placementEntities;
        placements.classTypes =
            scriptClasses_ != nullptr || context.bodyTypes != nullptr ? &placementTypes : nullptr;
        level_detail::LevelRecodeComponentData componentData;
        componentData.locate = &level_detail::LocateLevelComponentRows;
        componentData.cook = &level_detail::CookLevelComponentRows;
        componentData.user = &components;
        level_detail::LevelRecodeCells cells;
        cells.split = &level_detail::SplitLevelWithHlod;
        cells.user = static_cast<level_detail::LevelHlodSplitState*>(&hlod);
        cells.embed = &level_detail::EmbedLevelInstances;
        cells.embedUser = &embedding;
        cells.parts = &parts;
        // 나누지 않는 레벨은 파생 에셋을 모두 레벨과 함께 읽으므로 본문마다 모으지 않는다.
        if (streaming.enabled) {
            cells.visitNodes = &level_detail::CollectBodyDerivedAssets;
            cells.visitUser = &derivedAssets;
        }

        level_detail::LevelRecodeReport report;
        auto recoded = level_detail::RecodeLevelBodyCooked(
            allocator, registry, context.entry->id, editorBytes.Value(),
            WorldBodyTables{values.types.View(), values.subobjects.View()},
            LevelCookRegistryContext, "cooking", cooked, report, &placements, nullptr,
            cookComponents ? &componentData : nullptr, &cells,
            context.profile != nullptr ? context.profile->id.View() : StringView());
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
        if (auto merged = MergeWorldBodySoftUses(placementSoft.View(), cooked.softUses); !merged) {
            return LevelCookFail(context, AssetDiagnosticCode::None, merged.Error());
        }
    }

    if (auto checked = level_detail::CheckHlodParts(hlod, parts.View()); !checked) {
        return checked;
    }

    // 맵이 쓰는 agent는 본문을 해석해야 안다.
    if (navigationChecked_) {
        if (auto warned = navigation.WarnMissing(streaming.mapNavigation, navigation_.View());
            !warned) {
            return LevelCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    if (navigationFollowsModifiers_) {
        if (auto warned = navigation.WarnSurfaceless(streaming.mapNavigation); !warned) {
            return LevelCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 본문 Soft 쓰임을 쿠킹 색인으로 다시 분류한다(2.4절 — 저장과 같은 규칙).
    level_detail::LevelCookReferenceReader reader(context);
    for (const UniquePtr<level_detail::LevelEmbedSource>& source : embedding.sources) {
        if (auto added = reader.AddLevel(*source->context.entry); !added) {
            return added;
        }
    }

    {
        if (auto added =
                level_detail::AppendCookedBodyTypes(context, placementTypes.View(), cooked);
            !added) {
            return added;
        }

        // 본문에 들었거나 본문이 고른 Sparks 클래스가 함수에서 쓰는 에셋도 함께 상주한다
        // (SparksRelease 4.1절·4.1.1절).
        if (auto added = reader.AddScriptAssets(scriptClasses_, placementTypes.View(), cooked);
            !added) {
            return added;
        }

        level_detail::LevelCookReferences references(allocator);
        if (auto read = reader.Read(cooked.softUses.View(), references); !read) {
            return read;
        }

        values.references = Move(references.targets);
        values.soft = Move(references.soft);
    }

    // 다른 Level 행은 Cooked 본문이나 쿠킹한 배치 payload에 남은 값만 둔다(저장이 다른 Level 값에만
    // 행을 만들었으므로 같은 Level 판정은 다시 하지 않는다). 셀 본문이 쓰는 행도 주 레벨의 표에
    // 둔다(셀은 같은 레벨 에셋의 일부다).
    Array<Guid>& usedEntities = placementEntities;
    if (auto added = usedEntities.TryAppend(cooked.crossLevelEntities.View()); !added) {
        return LevelCookFail(context, AssetDiagnosticCode::None, added.Error());
    }

    for (const level_detail::LevelRecodePart& part : parts) {
        if (auto added = usedEntities.TryAppend(part.body.crossLevelEntities.View()); !added) {
            return LevelCookFail(context, AssetDiagnosticCode::None, added.Error());
        }
    }

    algo::Sort(usedEntities.View(), &level_entity_order::Less);
    for (LevelEntityLevel& row : editorEntities) {
        if (level_entity_order::Contains(usedEntities.View(), row.entity)) {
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
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    auto body = level_detail::PlaceLevelCookBody(cooked.bytes.View(), packBulk, packed, bulk);
    if (!body) {
        return LevelCookFail(context, AssetDiagnosticCode::None, body.Error());
    }

    if (auto made = level_detail::MakeStreamingCellRecords(streaming, parts, reader, packBulk, bulk,
                                                           values.cells);
        !made) {
        return made;
    }

    // 저장 태그로 선언한 파생 에셋도 레벨이나 셀이 참조한다(Docs/Design/AssetSystem 24.5절). 그래야
    // 쓰는 노드와 함께 로드되고 그동안 메모리에 남는다. 값 본문에는 그 id가 없다.
    if (auto placed = level_detail::PlaceLevelDerivedAssets(
            derivedAssets, embedding.sources.View(), hlod.source, values.references, values.cells);
        !placed) {
        return placed;
    }

    values.layerTypes = Move(streaming.layerTypes);
    values.hlodGrids = Move(streaming.hlodGrids);
    auto contentHash =
        level_detail::HashLevelContent({cooked, values.entities.View(), values.layerTypes.View(),
                                        values.cells.View(), parts.View()});
    if (!contentHash) {
        return LevelCookFail(context, AssetDiagnosticCode::InvalidContentHash, contentHash.Error());
    }

    context.contentHash = contentHash.Value();

    // navigation 데이터는 다시 짓지 않고 저장한 tile을 옮긴다(Navigation 5.6·8.4절).
    level_detail::LevelCookBody placedNavigation;
    if (auto placed = navigation.Place(streaming, packBulk, bulk, placedNavigation, values.cells);
        !placed) {
        return placed;
    }

    values.navigation = placedNavigation.data;
    values.navigationCodec = placedNavigation.codec;
    values.navigationRawBytes = placedNavigation.rawBytes;
    if (auto placed = lighting.Place(streaming, packBulk, bulk, values.lighting, values.cells);
        !placed) {
        return placed;
    }

    // 쿠킹 componentData 행은 본문과 같은 배치·codec 규칙이다(07-ComponentData.ko.md 7.4절 순서 5).
    if (auto placed =
            level_detail::PlaceLevelComponentRows(components, packBulk, bulk, values.componentData);
        !placed) {
        return placed;
    }

    if (auto moved =
            level_detail::MoveComponentRowsToCells(streaming, values.componentData, values.cells);
        !moved) {
        return moved;
    }

    if (auto built = level_detail::BuildStreamingCellTable(values.cells, values.cellTable);
        !built) {
        return LevelCookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    values.types.Clear();
    values.subobjects.Clear();
    SwapValue(values.types, cooked.description.types);
    SwapValue(values.subobjects, cooked.description.subobjects);
    values.body = body.Value().data;
    values.codec = body.Value().codec;
    values.rawBytes = body.Value().rawBytes;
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

Result<void> LevelCookProcessor::WriteLevelInputs(NuggetKeyWriter& writer,
                                                  const AssetIndexEntry& entry,
                                                  const AssetIndex& index) const noexcept {
    // 배치 쿠커 입력(16.37.3절 B5 — TypeId 순).
    writer.WriteU32(static_cast<uint32>(placementCookers_.Size()));
    for (const LevelPlacementCookerRow& row : placementCookers_) {
        writer.WriteGuid(row.type);
        if (auto written = row.cooker->WritePlacementKey(writer, entry, index); !written) {
            return written;
        }
    }

    // componentData 쿠커 입력(07-ComponentData.ko.md 7.4절 — TypeId 순).
    writer.WriteU32(static_cast<uint32>(componentCookers_.Size()));
    for (const LevelComponentDataCookerRow& row : componentCookers_) {
        writer.WriteGuid(row.type);
        if (auto written = row.cooker->WriteLevelKey(writer, entry, index); !written) {
            return written;
        }
    }

    // 월드 층 에셋 입력(Docs/Design/WorldStreaming/03-Cook.ko.md 3.6절 규칙 6).
    return level_detail::WriteStreamingLayerKey(*allocator_, writer, entry, index);
}

Result<bool> LevelCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                 const AssetIndexEntry& entry,
                                                 const AssetIndex& index) const noexcept {
    if (types_ == nullptr) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 셀에 굽는 레벨이다(Docs/Design/WorldStreaming 3.8절 7). 그 본문도 이 레벨의 쿠킹이 다시
    // 인코딩하므로 본문 타입과 Sparks 클래스는 이 레벨의 것과 합쳐 쓴다.
    Array<const AssetIndexEntry*> embedded(*allocator_);
    if (auto collected = level_detail::CollectEmbeddedLevels(*allocator_, entry, index, embedded);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    // HLOD 레벨의 본문도 이 레벨의 쿠킹이 다시 인코딩한다(Docs/Design/Hlod 5.5절).
    auto hlod = level_detail::FindLevelHlod(entry, index);
    if (!hlod) {
        return Result<bool>::Failure(hlod.Error());
    }

    if (hlod.Value().level != nullptr) {
        if (auto pushed = embedded.TryPushBack(hlod.Value().level); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    Array<TypeId> bodyTypes(*allocator_);
    auto invalid = AppendTypeTags(entry, LevelBodyTypeTagKey, bodyTypes);
    if (!invalid) {
        return Result<bool>::Failure(invalid.Error());
    }

    uint32 invalidTypes = invalid.Value();
    for (const AssetIndexEntry* level : embedded) {
        auto more = AppendTypeTags(*level, LevelBodyTypeTagKey, bodyTypes);
        if (!more) {
            return Result<bool>::Failure(more.Error());
        }

        invalidTypes += more.Value();
    }

    if (auto written = rows_.Write(writer, bodyTypes); !written) {
        return Result<bool>::Failure(written.Error());
    }

    writer.WriteU32(invalidTypes);
    if (auto written = WriteLevelInputs(writer, entry, index); !written) {
        return Result<bool>::Failure(written.Error());
    }

    writer.WriteList(embedded.Size());
    for (const AssetIndexEntry* level : embedded) {
        writer.WriteGuid(level->id.value);
        writer.WriteDigest(level->fingerprint.digest);
        if (auto written = WriteLevelInputs(writer, *level, index); !written) {
            return Result<bool>::Failure(written.Error());
        }

        for (const LevelComponentDataCookerRow& row : componentCookers_) {
            if (auto written = row.cooker->WriteEmbeddedLevelKey(writer, *level, index); !written) {
                return Result<bool>::Failure(written.Error());
            }
        }
    }

    // 스트리밍 행의 상자는 안쪽 레벨의 저장에서 온다(Docs/Design/WorldStreaming 3.10절 5). 색인에
    // 없는 레벨은 빈 해시라, 그 레벨이 생기면 다시 쿠킹한다.
    Array<level_detail::InstancedLevel> instanced(*allocator_);
    if (auto collected = level_detail::CollectInstancedLevels(*allocator_, entry, index, instanced);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    writer.WriteList(instanced.Size());
    for (const level_detail::InstancedLevel& level : instanced) {
        writer.WriteGuid(level.id.value);
        writer.WriteDigest(level.entry != nullptr ? level.entry->fingerprint.digest
                                                  : ContentHash{});
    }

    if (auto written = level_detail::WriteLevelLightingKey(writer, entry, index); !written) {
        return Result<bool>::Failure(written.Error());
    }

    // 굽기 결과가 없는 레벨의 키는 그대로다.
    if (hlod.Value().data != nullptr) {
        writer.WriteGuid(hlod.Value().data->id.value);
        writer.WriteDigest(hlod.Value().data->fingerprint.digest);
    }

    // Sparks 클래스 입력(03-SaveLoad.ko.md 3.7절 LP8a)이다(rows_.Write가 bodyTypes를 중복 없이
    // 줄였다).
    if (auto written = WriteScriptClassKeys(writer, scriptClasses_, bodyTypes.View(), *allocator_);
        !written) {
        return Result<bool>::Failure(written.Error());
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

    const auto* navigation = static_cast<const NavigationSettings*>(found);
    Array<NavAgentFingerprint> expected(*processor.allocator_);
    if (auto made = NavSettingsFingerprints(navigation, *names, expected); !made) {
        Log::Error(LogLevelCook,
                   "The project navigation agent fingerprints could not be computed ({Error})",
                   ErrorCodeName(made.Error()));
        return made;
    }

    processor.SetNavigationFingerprints(Move(expected));
    processor.SetNavigationFollowsModifiers(navigation->runtimeGeneration ==
                                            NavRuntimeGeneration::DynamicModifiersOnly);
    return Result<void>::Success();
}

void LevelCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                          const AssetIndexEntry& entry) const noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() == LevelHlodDataTagKey) {
            writer.WriteBool(failOnStaleHlod_);
            return;
        }
    }
}

Result<void> RegisterLevelCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LevelCookProcessor& processor = *static_cast<LevelCookProcessor*>(state);
    if (auto registered = table.Register(GeneratedType<LevelAsset>::Id(), processor); !registered) {
        return registered;
    }

    processor.types_ = &table.Types();
    processor.rows_.Bind(processor.types_, table.UnavailableTypes());
    if (table.Settings() != nullptr) {
        processor.SetFailOnStaleHlod(table.Settings()->failOnStaleHlod);
    }

    return Result<void>::Success();
}

} // namespace rocks
