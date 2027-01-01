#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookTargets.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/Package.generated.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabCook.h>
#include <PrefabEditor/PrefabEditing.h>
#include <AssetNugget/ScriptClassCookSource.h>
#include <AssetDatabase/ScriptClassTags.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <WorldBodyEditor/WorldBodyClassUses.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

#include "PrefabContentHash.h"
#include "PrefabCookShared.h"

// PrefabAsset 쿠킹 처리기다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C4–C8).
namespace rocks {

namespace prefab_cook {

// asset의 패키지(대상이면 열린 패키지, 아니면 의존 열기)에서 대표 PrefabAsset과 Package를 빌린 동안
// visit를 부른다.
Result<void> WithCook(AssetId asset, PrefabResolveSources::Visit visit, void* visitContext,
                      AssetDiagnostic* failure, void* user) noexcept {
    CookContext& context = *static_cast<CookSources*>(user)->context;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext access = context.access;
    ObjectHandle package = context.package;
    if (asset != context.entry->id) {
        auto opened = context.dependencies->Open(asset, failure);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        package = opened.Value();
    }

    auto representative = registry.FindChild(access, package, StringView());
    if (!representative) {
        return Result<void>::Failure(representative.Error());
    }

    auto owner = registry.Resolve<Package>(access, package);
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        if (borrowed.Error() == ErrorCode::TypeMismatch) {
            Log::Error(LogPrefabCook,
                       "Asset {Asset} referenced as a prefab is not a prefab; it cannot be cooked",
                       asset.value);
            return FailAsset<void>(failure, AssetDiagnosticCode::TypeMismatch,
                                   ErrorCode::TypeMismatch, asset);
        }

        return Result<void>::Failure(borrowed.Error());
    }

    auto ownerPointer = owner.Value().Get();
    if (!ownerPointer) {
        return Result<void>::Failure(ownerPointer.Error());
    }

    auto assetPointer = borrowed.Value().Get();
    if (!assetPointer) {
        return Result<void>::Failure(assetPointer.Error());
    }

    return visit(*ownerPointer.Value(), *assetPointer.Value(), visitContext);
}

PrefabResolveSources MakeCookSources(CookSources& user, ObjectRegistry& registry) noexcept {
    PrefabResolveSources sources;
    sources.with = &WithCook;
    sources.user = &user;
    // 처리기 캐시가 명령 밖까지 살아도 키(contentRevision 포함)가 낡은 원형을 막는다.
    sources.memoRevisionsMayChange = true;
    sources.names = registry.Names();
    return sources;
}

Result<void> Fail(CookContext& context, AssetDiagnosticCode code, ErrorCode error,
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

// 아래 호출의 진단을 그대로 옮긴다(빈 칸은 대상으로 채운다).
Result<void> Forward(CookContext& context, const AssetDiagnostic& diagnostic,
                     ErrorCode error) noexcept {
    if (context.failure != nullptr) {
        *context.failure = diagnostic;
        context.failure->error = error;
        if (context.failure->asset.IsNull()) {
            context.failure->asset = context.entry->id;
        }
    }

    return Result<void>::Failure(error);
}

const char* EntryKindName(PrefabOverrideEntryKind kind) noexcept {
    switch (kind) {
    case PrefabOverrideEntryKind::Value:
        return "value";
    case PrefabOverrideEntryKind::Key:
        return "key";
    case PrefabOverrideEntryKind::Added:
        return "added node";
    case PrefabOverrideEntryKind::Removed:
        return "removed node";
    case PrefabOverrideEntryKind::CrossReference:
        return "cross reference";
    }

    return "entry";
}

Result<void> AppendCookedClassTypes(const PrefabCookedArchetype& cooked,
                                    Array<TypeId>& out) noexcept {
    for (const PrefabArchetypeGraph& graph : cooked.archetype->Graphs()) {
        for (const WorldBodyType& row : graph.types) {
            if (auto pushed = out.TryPushBack(row.type); !pushed) {
                return pushed;
            }
        }
    }

    return out.TryAppend(cooked.classUses.View());
}

template <class T>
void SwapValue(T& left, T& right) noexcept {
    T held = Move(left);
    left = Move(right);
    right = Move(held);
}

// 에디터 PrefabAsset 칸과 맞바꿀 쿠킹 값이다(이동으로 맞바꾸므로 되돌리기는 할당하지 않는다).
struct CookValues {
    explicit CookValues(Allocator& allocator) noexcept
        : fields(allocator), soft(allocator), base(allocator), overrides(allocator),
          nested(allocator), crossReferences(allocator), aliases(allocator), pathAliases(allocator),
          references(allocator) {
    }

    BulkDataRef body{};
    // 원형 칸(노드 정보·표·노드 수·쿠킹 칸)이다.
    PrefabCookedFields fields;
    Array<SoftObjectRef<>> soft;
    SoftObjectRef<PrefabAsset> base;
    PrefabOverrideSet overrides;
    Array<PrefabPlacement> nested;
    Array<PrefabCrossReference> crossReferences;
    Array<PrefabNodeAlias> aliases;
    Array<PrefabPathAlias> pathAliases;
    // assetReferences 대상이다(맞바꾼 뒤에는 에디터 원소).
    Array<ObjectHandle> references;
};

// asset의 값 칸을 values와 맞바꾼다(할당하지 않는다 — 두 번 부르면 되돌린다).
Result<void> ExchangeValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle asset, CookValues& values) noexcept {
    auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    PrefabAsset& prefab = *pointer.Value();
    PrefabCookedFields& fields = values.fields;
    SwapValue(prefab.body, values.body);
    SwapValue(prefab.nodeInfo, fields.nodeInfo);
    SwapValue(prefab.bodyTypes, fields.bodyTypes);
    SwapValue(prefab.bodySubobjects, fields.bodySubobjects);
    SwapValue(prefab.softReferences, values.soft);
    SwapValue(prefab.objectCount, fields.objectCount);
    SwapValue(prefab.base, values.base);
    SwapValue(prefab.overrides, values.overrides);
    SwapValue(prefab.nested, values.nested);
    SwapValue(prefab.crossReferences, values.crossReferences);
    SwapValue(prefab.aliases, values.aliases);
    SwapValue(prefab.pathAliases, values.pathAliases);
    SwapValue(prefab.cookedRevision, fields.cookedRevision);
    SwapValue(prefab.cookedPaths, fields.cookedPaths);
    SwapValue(prefab.cookedNodePaths, fields.cookedNodePaths);
    SwapValue(prefab.cookedAliases, fields.cookedAliases);
    SwapValue(prefab.cookedPathAliases, fields.cookedPathAliases);
    SwapValue(prefab.cookedGraphs, fields.cookedGraphs);
    return Result<void>::Success();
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

// asset의 assetReferences를 values.references와 맞바꾼다(scratch는 두 방향 원소 수만큼 예약해
// 둔다). 실패하면 배열은 그대로이고, 배열 되돌리기까지 실패하면 restored가 거짓이다.
Result<void> ExchangeReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                ObjectHandle asset, CookValues& values,
                                Array<ObjectHandle>& scratch, bool& restored) noexcept {
    restored = true;
    // 쓰기 빌림을 배열 바꾸기가 끝날 때까지 쥔다(Registry 참조 API는 빌린 객체의 배열만 받는다).
    auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    PrefabAsset& prefab = *pointer.Value();
    scratch.Clear();
    for (usize index = 0; index < prefab.assetReferences.Size(); ++index) {
        if (auto pushed = scratch.TryPushBack(prefab.assetReferences[index]); !pushed) {
            return pushed;
        }
    }

    if (auto replaced = ReplaceReferences(registry, access, asset, prefab.assetReferences,
                                          values.references.View(), scratch.View(), restored);
        !replaced) {
        return replaced;
    }

    SwapValue(values.references, scratch);
    return Result<void>::Success();
}

bool AssetIdLess(const AssetId& left, const AssetId& right) noexcept {
    return GuidLess(left.value, right.value);
}

// 정렬된 ids에 asset이 있는지다.
bool ContainsAsset(Span<const AssetId> ids, AssetId asset) noexcept {
    usize low = 0;
    usize high = ids.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (AssetIdLess(ids[middle], asset)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < ids.Size() && ids[low] == asset;
}

} // namespace prefab_cook

PrefabCookProcessor::PrefabCookProcessor(Allocator& allocator) noexcept
    : allocator_(&allocator), archetypes_(allocator), rows_(allocator), sources_(allocator) {
}

Result<void> PrefabCookProcessor::WriteClosureKey(NuggetKeyWriter& writer,
                                                  Span<const AssetId> starts,
                                                  const AssetIndex& index,
                                                  AssetId subject) const noexcept {
    if (types_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 구성 닫힘: starts에서 Hard 의존을 따라 PrefabAsset 항목만 걷는다(starts 포함).
    Array<AssetId> closure(*allocator_);
    if (auto walked = CollectIndexHardClosure(index, starts, GeneratedType<PrefabAsset>::Id(),
                                              closureLimit_, closure);
        !walked) {
        if (walked.Error() == ErrorCode::CapacityExceeded) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Asset {Asset} reaches more than {Limit} prefabs through hard "
                       "dependencies; its cook key cannot be derived",
                       subject.value, closureLimit_);
        }

        return walked;
    }

    Array<TypeId> bodyTypes(*allocator_);
    uint32 invalid = 0;
    for (const AssetId member : closure) {
        auto found = index.FindById(member);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        auto appended = AppendTypeTags(*found.Value(), PrefabBodyTypeTagKey, bodyTypes);
        if (!appended) {
            return Result<void>::Failure(appended.Error());
        }

        invalid += appended.Value();
    }

    if (auto written = rows_.Write(writer, bodyTypes); !written) {
        return written;
    }

    writer.WriteU32(invalid);
    writer.WriteU32(flattenVersion_);
    // 닫힘 prefab들이 쓰는 Sparks 클래스의 코드다(rows_.Write가 bodyTypes를 중복 없이 줄였다).
    return WriteScriptClassKeys(writer, scriptClasses_, bodyTypes.View(), *allocator_);
}

void PrefabCookProcessor::SetScriptClassCookSource(const ScriptClassCookSource* source) noexcept {
    scriptClasses_ = source;
    // 기억한 원천은 앞 프로그램의 클래스 에셋을, 원형은 그 클래스의 TypeLease를 담는다.
    ReleaseTypes();
}

void PrefabCookProcessor::ReleaseTypes() noexcept {
    sources_.Clear();
    archetypes_.Clear();
    rows_.Clear();
}

Result<void> PrefabCookProcessor::AppendCookDependencies(const AssetIndexEntry& entry,
                                                         Array<AssetId>& out) const noexcept {
    if (scriptClasses_ == nullptr) {
        return Result<void>::Success();
    }

    // 해석하지 못한 태그 값은 여기서 보지 않는다(cookKey가 그 수를 담고 본문 해석이 판정한다).
    // 기준·중첩 prefab은 Hard 의존이라 자기 차례에 같은 물음을 받는다.
    Array<TypeId> bodyTypes(out.GetAllocator());
    if (auto listed = AppendTypeTags(entry, PrefabBodyTypeTagKey, bodyTypes); !listed) {
        return Result<void>::Failure(listed.Error());
    }

    for (const TypeId& type : bodyTypes) {
        if (auto appended = scriptClasses_->AppendClassAssets(type, out); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabCookProcessor::AddClassAssets(const PrefabCookedArchetype& cooked,
                                                 CookSource& source) const noexcept {
    if (scriptClasses_ == nullptr) {
        return Result<void>::Success();
    }

    Array<TypeId> classTypes(source.classAssets.GetAllocator());
    if (auto listed = prefab_cook::AppendCookedClassTypes(cooked, classTypes); !listed) {
        return listed;
    }

    for (const TypeId& type : classTypes) {
        if (auto appended = scriptClasses_->AppendClassAssets(type, source.classAssets);
            !appended) {
            return appended;
        }
    }

    // 부분집합 판정이 찾아본다(중복은 남아도 된다).
    algo::Sort(source.classAssets.View(), &prefab_cook::AssetIdLess);
    Array<SoftObjectRef<>> values(source.softUses.GetAllocator());
    for (const AssetId asset : source.classAssets) {
        SoftObjectRef<> value(values.GetAllocator());
        value.asset = asset;
        if (auto pushed = values.TryPushBack(Move(value)); !pushed) {
            return pushed;
        }
    }

    // 본문 값과 같은 정렬·병합 규칙이다(본문이 Soft로만 쓰던 에셋도 Hard가 된다).
    return AddWorldBodyPlainSoftUses(values.View(), source.softUses);
}

Result<bool> PrefabCookProcessor::WriteDerivedKey(NuggetKeyWriter& writer,
                                                  const AssetIndexEntry& entry,
                                                  const AssetIndex& index) const noexcept {
    const AssetId start = entry.id;
    if (auto written = WriteClosureKey(writer, Span<const AssetId>(&start, 1), index, entry.id);
        !written) {
        return Result<bool>::Failure(written.Error());
    }

    return Result<bool>::Success(true);
}

Result<const PrefabCookProcessor::CookSource*>
PrefabCookProcessor::PrepareSource(CookContext& context, AssetId prefab) const noexcept {
    using Out = Result<const CookSource*>;
    using prefab_cook::Fail;
    using prefab_cook::Forward;
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;

    // C4 2: 편집기 해석(쿠커 공급, Editor 구성 — 처리기 캐시).
    prefab_cook::CookSources user{&context};
    const PrefabResolveSources sources = prefab_cook::MakeCookSources(user, registry);
    AssetDiagnostic diagnostic;
    auto editor = GetPrefabArchetypeById(archetypes_, sources, allocator, *types_,
                                         ClassDefaultsConfiguration::Editor, prefab, &diagnostic);
    if (!editor) {
        (void)Forward(context, diagnostic, editor.Error());
        return Out::Failure(editor.Error());
    }

    const ContentHash editorKey = editor.Value()->ResolvedRevision();
    const StringView profileId = prefab_cook::ProfileIdOf(context);
    for (const CookSource& source : sources_) {
        if (source.prefab == prefab && source.editorKey == editorKey &&
            source.profile.View() == profileId) {
            return Out::Success(&source);
        }
    }

    // C4 3(16.37.3절 B8): Cooked 적용이 거부하는 진단만 쿠킹 오류다.
    const Span<const PrefabArchetypeIssue> issues = editor.Value()->ResolveIssues();
    const PrefabArchetypeIssue* rejected = nullptr;
    for (const PrefabArchetypeIssue& found : issues) {
        if (IsPrefabCookedRejectedIssue(found.issue.code)) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Prefab {Prefab} cannot be cooked: {Kind} {Code} at entry {Entry}",
                       prefab.value, prefab_cook::EntryKindName(found.issue.kind),
                       AssetDiagnosticName(found.issue.code), found.issue.entry);
            rejected = rejected != nullptr ? rejected : &found;
            continue;
        }

        Log::Warning(prefab_cook::LogPrefabCook,
                     "Prefab {Prefab} is cooked with a resolve issue: {Kind} {Code} at entry "
                     "{Entry}",
                     prefab.value, prefab_cook::EntryKindName(found.issue.kind),
                     AssetDiagnosticName(found.issue.code), found.issue.entry);
    }

    if (rejected != nullptr) {
        (void)Fail(context, rejected->issue.code, ErrorCode::InvalidArgument,
                   rejected->layer.asset);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // C5 6: 쿠킹 키(Cooked 구성 걷기 키 + 평탄화 판).
    auto revision = ComputePrefabCookedRevision(sources, allocator, *types_, prefab, &diagnostic,
                                                flattenVersion_);
    if (!revision) {
        (void)Forward(context, diagnostic, revision.Error());
        return Out::Failure(revision.Error());
    }

    // C5: Cooked 다시 쓰기.
    PrefabCookedArchetype cooked(allocator);
    if (auto made = CookPrefabArchetype(allocator, *types_, registry.Names(), *editor.Value(),
                                        revision.Value(), cooked, &diagnostic, profileId);
        !made) {
        (void)Forward(context, diagnostic, made.Error());
        return Out::Failure(made.Error());
    }

    if (cooked.omitted != 0) {
        Log::Debug(prefab_cook::LogPrefabCook,
                   "Prefab {Prefab} cook removed {Count} editor-only nodes", prefab.value,
                   cooked.omitted);
    }

    // 원형과 Soft 쓰임은 원형 캐시와 같이 쿠킹 allocator의 것이고 처리기가 사는 동안 산다(호스트는
    // 쿠킹 명령마다 처리기를 만든다).
    CookSource source(allocator);
    source.prefab = prefab;
    if (auto named = source.profile.TryAssign(profileId); !named) {
        (void)Fail(context, AssetDiagnosticCode::None, named.Error());
        return Out::Failure(named.Error());
    }

    source.editorKey = editorKey;
    source.editor = editor.Value();
    source.cookedKey = revision.Value();
    source.softUses = Move(cooked.softUses);
    if (auto added = AddClassAssets(cooked, source); !added) {
        (void)Fail(context, AssetDiagnosticCode::None, added.Error());
        return Out::Failure(added.Error());
    }

    source.classUses = Move(cooked.classUses);
    source.cooked = Move(cooked.archetype);
    if (!sources_.TryPushBack(Move(source))) {
        (void)Fail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return Out::Success(&sources_[sources_.Size() - 1]);
}

Result<void> PrefabCookProcessor::Cook(CookContext& context) const noexcept {
    using prefab_cook::Fail;
    if (context.allocator == nullptr || context.registry == nullptr || context.entry == nullptr ||
        context.index == nullptr || context.hooks == nullptr || context.dependencies == nullptr ||
        context.bulkSource == nullptr || types_ == nullptr) {
        // 호출 계약 위반이다(쿠킹 실행기는 모든 칸을 채운다) — 빠진 칸을 남긴다.
        Log::Error(prefab_cook::LogPrefabCook,
                   "Prefab {Prefab} cook context is incomplete (allocator {Allocator}, registry "
                   "{Registry}, entry {Entry}, index {Index}, hooks {Hooks}, dependencies "
                   "{Dependencies}, bulk source {Bulk}, registered {Registered})",
                   context.entry != nullptr ? context.entry->id.value : Guid{},
                   context.allocator != nullptr, context.registry != nullptr,
                   context.entry != nullptr, context.index != nullptr, context.hooks != nullptr,
                   context.dependencies != nullptr, context.bulkSource != nullptr,
                   types_ != nullptr);
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext access = context.access;
    const AssetId id = context.entry->id;
    auto representative = registry.FindChild(access, context.package, StringView());
    if (!representative) {
        return Fail(context, AssetDiagnosticCode::None, representative.Error());
    }

    const ObjectHandle asset = representative.Value();
    usize editorReferences = 0;
    {
        auto borrowed = registry.Resolve<PrefabAsset>(access, asset);
        if (!borrowed) {
            return Fail(context,
                        borrowed.Error() == ErrorCode::TypeMismatch
                            ? AssetDiagnosticCode::TypeMismatch
                            : AssetDiagnosticCode::None,
                        borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Fail(context, AssetDiagnosticCode::None, pointer.Error());
        }

        editorReferences = pointer.Value()->assetReferences.Size();
    }

    // C4 2–C5: 쿠킹 원천(편집기 해석·진단 판정·쿠킹 키·평탄화 — 레벨 배치 쿠커와 함께 기억한다).
    auto prepared = PrepareSource(context, id);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    const PrefabArchetype& archetype = *prepared.Value()->cooked;
    const Span<const AssetId> classAssets = prepared.Value()->classAssets.View();

    if (context.bodyTypes != nullptr) {
        for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
            for (const WorldBodyType& row : graph.types) {
                if (auto pushed = context.bodyTypes->TryPushBack(row.type); !pushed) {
                    return Fail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }

        if (auto added = context.bodyTypes->TryAppend(prepared.Value()->classUses.View()); !added) {
            return Fail(context, AssetDiagnosticCode::None, added.Error());
        }
    }

    // C6: Cooked 본문 Soft 쓰임을 쿠킹 색인으로 다시 분류한다.
    Array<WorldBodyReferenceRow> rows(allocator);
    {
        AssetDiagnostic classified;
        if (auto done = ClassifyWorldBodyReferences(allocator, *context.index,
                                                    prepared.Value()->softUses.View(),
                                                    PrefabReferenceRules(id), rows, &classified);
            !done) {
            return Fail(context, classified.code, done.Error(), classified.related);
        }
    }

    // 부분집합 판정의 닫힘 C(편집기 Hard 닫힘 — 대상 포함)와 C 구성원의 Soft 의존이다.
    Array<AssetId> closure(allocator);
    if (auto walked = CollectIndexHardClosure(*context.index, Span<const AssetId>(&id, 1), TypeId{},
                                              closureLimit_, closure);
        !walked) {
        if (walked.Error() == ErrorCode::CapacityExceeded) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Prefab {Prefab} reaches more than {Limit} assets through hard "
                       "dependencies; it cannot be cooked",
                       id.value, closureLimit_);
        }

        return Fail(context, AssetDiagnosticCode::None, walked.Error());
    }

    Array<AssetId> closureSoft(allocator);
    for (const AssetId member : closure) {
        auto found = context.index->FindById(member);
        if (!found) {
            if (found.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Fail(context, AssetDiagnosticCode::None, found.Error());
        }

        for (const PackageDependencyEntry& dependency : found.Value()->dependencies) {
            if (dependency.kind == PackageDependencyKind::Soft) {
                if (auto pushed = closureSoft.TryPushBack(dependency.asset); !pushed) {
                    return Fail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }
    }

    algo::Sort(closure.View(), &prefab_cook::AssetIdLess);
    algo::Sort(closureSoft.View(), &prefab_cook::AssetIdLess);

    prefab_cook::CookValues values(allocator);
    Array<AssetId> hardTargets(allocator);
    const auto noteMissing = [&](const SoftObjectRef<>& value) noexcept {
        Log::Warning(prefab_cook::LogPrefabCook,
                     "Prefab {Prefab} references '{Path}' of asset {Target}, which the cook index "
                     "or the asset does not contain; it is left out of the dependencies",
                     id.value, value.objectPath.View(), value.asset.value);
        if (context.warnings != nullptr) {
            CookDiagnostic warning;
            warning.code = AssetDiagnosticCode::MissingDependency;
            warning.warning = true;
            warning.asset = id;
            warning.related = value.asset;
            if (auto pushed = context.warnings->TryPushBack(warning); !pushed) {
                return Fail(context, AssetDiagnosticCode::None, pushed.Error());
            }
        }

        return Result<void>::Success();
    };
    const auto failUnlisted = [&](AssetId target) noexcept {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Prefab {Prefab} uses asset {Target} that the saved dependency lists of it and "
                   "its base and nested prefabs do not contain; resave them to refresh their "
                   "dependencies before cooking",
                   id.value, target.value);
        return Fail(context, AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, target);
    };
    for (const WorldBodyReferenceRow& row : rows) {
        if (row.issue == WorldBodyReferenceIssue::Missing) {
            if (auto noted = noteMissing(row.value); !noted) {
                return noted;
            }

            continue;
        }

        if (row.kind != WorldBodyReferenceKind::Hard && row.kind != WorldBodyReferenceKind::Soft) {
            continue;
        }

        const bool soft = row.kind == WorldBodyReferenceKind::Soft;
        const AssetId target = row.value.asset;
        // 클래스가 쓰는 에셋은 저장한 의존에 없다(프로그램이 바꾼다 — AppendCookDependencies가
        // 쿠킹 대상에 넣었다).
        const bool isHard = prefab_cook::ContainsAsset(closure.View(), target) ||
                            prefab_cook::ContainsAsset(classAssets, target);
        const bool isListed = isHard || prefab_cook::ContainsAsset(closureSoft.View(), target);
        const bool inClosure = soft ? isListed : isHard;
        // 에셋은 있는데 안쪽 객체가 없으면 저장이 Soft로 남겼다. 없는 대상과 같이
        // 다룬다(LevelPackage 2.4절).
        const bool mayBeLost =
            !soft && !row.required && isListed && row.value.objectPath.ByteCount() != 0;
        if (!inClosure && !mayBeLost) {
            return failUnlisted(target);
        }

        if (soft) {
            SoftObjectRef<> value(allocator);
            if (auto assigned = value.TryAssign(row.value); !assigned) {
                return Fail(context, AssetDiagnosticCode::None, assigned.Error());
            }

            if (auto pushed = values.soft.TryPushBack(Move(value)); !pushed) {
                return Fail(context, AssetDiagnosticCode::None, pushed.Error());
            }

            continue;
        }

        // Hard 대상은 쿠커가 연 의존 패키지의 객체다(쿠킹 패키지에 import로 쓰인다).
        AssetDiagnostic opened;
        auto package = context.dependencies->Open(target, &opened);
        if (!package) {
            return Fail(context, opened.code, package.Error(), target);
        }

        auto object =
            row.value.objectPath.ByteCount() == 0
                ? registry.FindChild(access, package.Value(), StringView())
                : registry.FindObject(access, package.Value(), row.value.objectPath.View());
        if (!object && mayBeLost && object.Error() == ErrorCode::NotFound) {
            if (auto noted = noteMissing(row.value); !noted) {
                return noted;
            }

            continue;
        }

        if (!object) {
            return Fail(context, AssetDiagnosticCode::MissingDependency, object.Error(), target);
        }

        if (!inClosure) {
            return failUnlisted(target);
        }

        if (!values.references.TryPushBack(object.Value()) ||
            (!prefab_cook::ContainsAsset(hardTargets.View(), target) &&
             !hardTargets.TryPushBack(target))) {
            return Fail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
        }

        algo::Sort(hardTargets.View(), &prefab_cook::AssetIdLess);
    }

    // C7: Hard 닫힘 예산(경고 — 게시는 막지 않는다).
    if (!hardTargets.IsEmpty()) {
        Array<AssetId> pulled(allocator);
        if (auto walked = CollectIndexHardClosure(*context.index, hardTargets.View(), TypeId{},
                                                  closureLimit_, pulled);
            !walked) {
            return Fail(context, AssetDiagnosticCode::None, walked.Error());
        }

        if (pulled.Size() > budget_) {
            AssetId largest{};
            usize largestCount = 0;
            Array<AssetId> one(allocator);
            for (const AssetId target : hardTargets) {
                if (auto walked =
                        CollectIndexHardClosure(*context.index, Span<const AssetId>(&target, 1),
                                                TypeId{}, closureLimit_, one);
                    !walked) {
                    return Fail(context, AssetDiagnosticCode::None, walked.Error());
                }

                if (one.Size() > largestCount) {
                    largestCount = one.Size();
                    largest = target;
                }
            }

            Log::Warning(prefab_cook::LogPrefabCook,
                         "Prefab {Prefab} pulls {Count} assets through hard dependencies "
                         "(budget {Budget}); the largest is {Dependency} with {DependencyCount}",
                         id.value, pulled.Size(), budget_, largest.value, largestCount);
            if (context.warnings != nullptr) {
                CookDiagnostic warning;
                warning.code = AssetDiagnosticCode::PrefabDependencyBudget;
                warning.warning = true;
                warning.asset = id;
                warning.related = largest;
                warning.setting = pulled.Size() > NumericLimits<uint32>::Max()
                                      ? NumericLimits<uint32>::Max()
                                      : static_cast<uint32>(pulled.Size());
                if (auto pushed = context.warnings->TryPushBack(warning); !pushed) {
                    return Fail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }
        }
    }

    // 쿠킹 칸과 본문 bulk(패키지 안 — 게임 해석이 Package::BulkBytes로 읽는다)다.
    if (auto filled = MakePrefabCookedFields(archetype, values.fields); !filled) {
        return Fail(context, AssetDiagnosticCode::None, filled.Error());
    }

    auto contentHash = prefab_cook::HashPrefabContent(values.fields);
    if (!contentHash) {
        return Fail(context, AssetDiagnosticCode::InvalidContentHash, contentHash.Error());
    }

    context.contentHash = contentHash.Value();
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    // 본문은 부분 그래프 byte를 이은 것이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절
    // E6 — 그래프 경계는 cookedGraphs).
    if (!values.fields.body.IsEmpty()) {
        auto body = bulk.Add(values.fields.body.View(), PackageBulkPlacement::Package);
        if (!body) {
            return Fail(context, AssetDiagnosticCode::None, body.Error());
        }

        values.body = body.Value();
    }

    // 쿠킹 값으로 바꾸고 쓴 뒤, 성공·실패 모두 에디터 값을 되돌린다(레벨 처리기와 같다).
    Array<ObjectHandle> scratch(allocator);
    const usize scratchSize =
        editorReferences > values.references.Size() ? editorReferences : values.references.Size();
    if (auto reserved = scratch.TryReserve(scratchSize); !reserved) {
        return Fail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    {
        bool intact = true;
        if (auto exchanged =
                prefab_cook::ExchangeReferences(registry, access, asset, values, scratch, intact);
            !exchanged) {
            if (!intact) {
                Log::Error(prefab_cook::LogPrefabCook,
                           "Prefab {Prefab} cook could not restore the editor asset references "
                           "after a failed swap ({Error}); the open editor package is no longer "
                           "valid",
                           id.value, ErrorCodeName(exchanged.Error()));
            }

            return Fail(context, AssetDiagnosticCode::None, exchanged.Error());
        }

        if (auto exchanged = prefab_cook::ExchangeValues(registry, access, asset, values);
            !exchanged) {
            (void)prefab_cook::ExchangeReferences(registry, access, asset, values, scratch, intact);
            return Fail(context, AssetDiagnosticCode::None, exchanged.Error());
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

    bool intact = true;
    Result<void> restored = prefab_cook::ExchangeValues(registry, access, asset, values);
    if (restored) {
        restored =
            prefab_cook::ExchangeReferences(registry, access, asset, values, scratch, intact);
    }

    if (!restored) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Prefab {Prefab} cook could not restore the editor asset after writing "
                   "({Error}); the open editor package now holds cooked values and must be closed "
                   "without saving",
                   id.value, ErrorCodeName(restored.Error()));
        return Fail(context, AssetDiagnosticCode::None, restored.Error());
    }

    if (writeError != ErrorCode::None) {
        if (writeError != ErrorCode::OutOfMemory) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Prefab {Prefab} cooked package could not be written: {Error} (diagnostic "
                       "{Code})",
                       id.value, ErrorCodeName(writeError),
                       context.failure != nullptr ? AssetDiagnosticName(context.failure->code)
                                                  : AssetDiagnosticName(AssetDiagnosticCode::None));
        }

        return Result<void>::Failure(writeError);
    }

    return Result<void>::Success();
}

Result<void> RegisterPrefabCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabCookProcessor& processor = *static_cast<PrefabCookProcessor*>(state);
    if (auto registered = table.Register(GeneratedType<PrefabAsset>::Id(), processor);
        !registered) {
        return registered;
    }

    if (processor.types_ != &table.Types()) {
        processor.archetypes_.Clear();
        processor.sources_.Clear();
        processor.types_ = &table.Types();
    }

    processor.rows_.Bind(processor.types_, table.UnavailableTypes());

    return Result<void>::Success();
}

} // namespace rocks
