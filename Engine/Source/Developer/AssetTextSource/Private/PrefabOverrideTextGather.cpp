#include <AssetTextSource/PrefabOverrideTextGather.h>

#include "AssetTextSourceAllocator.h"
#include "AssetTextSourceGather.h"
#include "PrefabArchetypeTextsAccess.h"
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabGraphStage.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

// prefab override 집합에 저장된 에셋 문구 모으기(Docs/Design/Localization 7.3절 "LZ5c3d2c 구현
// 규칙").
namespace rocks {

namespace {

constexpr LogCategory LogOverrideText{"AssetTextSource"};

// 노드 글자 마디 사이 글자다(site·경로 Guid·NodeGuid — 자리 글자의 `/`와 겹치지 않는다).
constexpr char OverrideNodeSeparator = '|';
constexpr StringView OverrideNodeSeparatorText = "|";

// 자리 글자의 노드 글자 구분 글자다(GatherAssetTexts가 node 뒤에 붙인다 — site에 둘 수 없다).
constexpr char FieldNodeSeparatorChar = '/';

// 원형을 올리는 본문 단계의 label이다(본문 단계 오류 로그에 나온다).
constexpr const char* OverrideArchetypeLabel = "Prefab override archetype";

bool ValidSite(StringView site) noexcept {
    if (site.IsEmpty()) {
        return false;
    }

    for (const char c : site) {
        if (c == OverrideNodeSeparator || c == FieldNodeSeparatorChar) {
            return false;
        }
    }

    return true;
}

// 미리 센 빼기 키의 계약이다(비면 함수가 센다 — 주면 칸마다 같은 원형을 센 키).
bool ValidArchetypeTexts(const PrefabOverrideTextInput& input) noexcept {
    const Span<const PrefabArchetypeTexts* const> keys = input.archetypeTexts;
    if (keys.IsEmpty()) {
        return true;
    }

    if (keys.Size() != 1 + input.nested.Size()) {
        return false;
    }

    for (usize index = 0; index < keys.Size(); ++index) {
        const PrefabArchetype* expected =
            index == 0 ? input.archetype.Get() : input.nested[index - 1].Get();
        if (keys[index] == nullptr || keys[index]->Archetype() != expected) {
            return false;
        }
    }

    return true;
}

// 입력 계약이다(층 원형 기준은 펼치기가 받지 않는다 — 집합 내용과 무관하게 앞에서 거부한다).
bool ValidOverrideInput(const PrefabOverrideTextInput& input) noexcept {
    if (input.types == nullptr || input.names == nullptr || input.archetype.Get() == nullptr ||
        input.set == nullptr || input.asset.IsEmpty() || input.file.IsEmpty() ||
        !ValidSite(input.site)) {
        return false;
    }

    if (!detail::PlainEditorPrefabArchetype(*input.archetype)) {
        return false;
    }

    for (const SharedPtr<const PrefabArchetype>& nested : input.nested) {
        if (nested.Get() == nullptr) {
            return false;
        }
    }

    return ValidArchetypeTexts(input);
}

// 앞 거르기 걷기의 콜백이다(수만 센다 — ScanPrefabOverrideTexts가 visited로 돌려준다).
Result<void> CountOverrideText(void*, const PrefabOverrideTextSite&,
                               const TextWireValue&) noexcept {
    return Result<void>::Success();
}

// 집합이 새 객체를 더하는지다(추가 Object·선언 subobject 노드 — 그 클래스 기본값 문구는 record에
// Text가 없어도 생긴다. NestedInstance는 nested 원형 문구라 빠지므로 세지 않는다).
bool AddsObjects(const PrefabOverrideSet& set) noexcept {
    for (const PrefabAddedNode& added : set.added) {
        if (added.kind != PrefabAddedNodeKind::NestedInstance) {
            return true;
        }
    }

    return false;
}

// 펼친 원형 노드 index의 노드 글자다(`<site>|<경로 Guid>|…|<NodeGuid>`).
Result<void> OverrideNodeText(StringView site, const PrefabArchetype& archetype, uint32 index,
                              String& out) noexcept {
    out.Clear();
    if (auto appended = out.TryAppend(site); !appended) {
        return appended;
    }

    for (const Guid& step : archetype.Paths()[archetype.NodePaths()[index]].path) {
        if (auto separated = out.TryAppend(OverrideNodeSeparatorText); !separated) {
            return separated;
        }

        if (auto appended = detail::AppendGuidText(step, out); !appended) {
            return appended;
        }
    }

    if (auto separated = out.TryAppend(OverrideNodeSeparatorText); !separated) {
        return separated;
    }

    return detail::AppendGuidText(archetype.NodeInfo()[index].node, out);
}

// 원형을 registry에 올리고(PrefabGraphStage) root마다 모은다. named가 거짓이면 노드 글자 없이
// 모은다(빼기 기준 — 자리 글자를 쓰지 않는다). root 고정은 이 함수 안에서 끝난다(부르는 쪽이 뒤에
// Registry를 닫는다).
Result<void> StageAndGather(const PrefabOverrideTextInput& input, const PrefabArchetype& archetype,
                            bool named, ObjectRegistry& registry, const ObjectAccessContext& access,
                            AssetTextGatherResult& out) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    WorldBodyLoadOptions load = detail::MakeAssetTextLoadOptions();
    load.limits = MakePrefabGraphLimits();
    load.label = OverrideArchetypeLabel;
    PrefabGraphStage stage(allocator);
    if (auto begun = stage.Begin(registry, *input.types, access, archetype, load, {}); !begun) {
        return begun;
    }

    const Span<const uint32> roots = archetype.Roots();
    Array<ObjectHandle> rootHandles(allocator);
    Array<RootRef<Object>> held(allocator);
    if (auto reserved = rootHandles.TryReserve(roots.Size()); !reserved) {
        return reserved;
    }

    if (auto sized = held.TryResize(roots.Size()); !sized) {
        return sized;
    }

    {
        // Commit하지 않고 나가면 transaction이 생성 역순으로 Rollback한다.
        ConstructionContext transaction(registry, access);
        auto staged = stage.Stage(transaction, nullptr, nullptr);
        if (!staged) {
            return Result<void>::Failure(staged.Error());
        }

        for (const uint32 root : roots) {
            (void)rootHandles.TryPushBack(staged.Value()[root]);
        }

        if (auto committed = transaction.Commit(rootHandles.View(), held.View()); !committed) {
            return committed;
        }
    }

    if (auto finished = stage.Finish(); !finished) {
        return finished;
    }

    String node(TextAllocator());
    AssetTextGatherResult gathered;
    for (usize index = 0; index < roots.Size(); ++index) {
        if (named) {
            if (auto made = OverrideNodeText(input.site, archetype, roots[index], node); !made) {
                return made;
            }
        }

        if (auto done =
                detail::GatherNodeTexts(registry, access, rootHandles[index], node.View(),
                                        input.asset, input.file, input.resolver, gathered, out);
            !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

// 원형 하나를 새 임시 Registry에 올려 모으고 Registry를 닫는다. 노드 0개 원형은 모을 것이 없다.
Result<void> GatherArchetype(const PrefabOverrideTextInput& input, const PrefabArchetype& archetype,
                             bool named, AssetTextGatherResult& out) noexcept {
    if (archetype.NodeCount() == 0) {
        return Result<void>::Success();
    }

    RegistryOptions options;
    options.names = input.names;
    ObjectRegistry temporary(detail::AssetTextSourceAllocator(), *input.types,
                             detail::AssetTextRegistryContext, options);
    const ObjectAccessContext access = temporary.OwnerAccess();
    // 부르는 쪽이 다른 Registry의 접근 scope 안이어도 임시 Registry는 그 문맥으로 연다.
    ObjectAccessScope scope(access);
    WorldBodyRegistryBinding binding("Prefab", archetype.Asset().value, "text gathering");
    Result<void> gathered = Result<void>::Success();
    for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
        if (WorldBodyNeedsBinding(*input.types, graph.types.View())) {
            gathered = binding.Bind(temporary);
            break;
        }
    }

    if (gathered) {
        gathered = StageAndGather(input, archetype, named, temporary, access, out);
    }

    auto closed = temporary.Shutdown(access);
    binding.Release(closed.IsOk());
    if (!gathered) {
        return gathered;
    }

    return closed;
}

// 빼기 키 모으기의 asset·file 자리 값이다(GatherAssetTexts가 빈 값을 받지 않는다 — 키는
// id·원문만 쓰고 이 값은 버린다).
constexpr StringView ArchetypeKeyAsset = "<prefab archetype>";
constexpr StringView ArchetypeKeyFile = "<prefab archetype>";

// 펼친 원형 결과에서 어느 빼기 키에든 있는 것을 빼고 out 뒤에 붙인다(문구마다 키 글자를 한 번
// 짓는다).
Result<void> AppendChanged(Span<const PrefabArchetypeTexts* const> keys,
                           AssetTextGatherResult& expanded, AssetTextGatherResult& out) noexcept {
    for (TextSyncText& text : expanded.texts) {
        auto pairKey = detail::PrefabTextPairKey(text);
        if (!pairKey) {
            return Result<void>::Failure(pairKey.Error());
        }

        bool covered = false;
        for (const PrefabArchetypeTexts* archetypeKeys : keys) {
            if (detail::PrefabArchetypeTextsAccess::ContainsPair(*archetypeKeys,
                                                                 pairKey.Value().View())) {
                covered = true;
                break;
            }
        }

        if (covered) {
            continue;
        }

        if (auto pushed = out.texts.TryPushBack(Move(text)); !pushed) {
            return pushed;
        }
    }

    for (AssetCodeTextUse& use : expanded.codeTexts) {
        bool covered = false;
        for (const PrefabArchetypeTexts* archetypeKeys : keys) {
            if (archetypeKeys->CoversCode(use.key.View())) {
                covered = true;
                break;
            }
        }

        if (covered) {
            continue;
        }

        if (auto pushed = out.codeTexts.TryPushBack(Move(use)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 같은 원형이 앞 nested 칸에 이미 있는지다(같은 원형은 한 번만 올린다).
bool SeenBefore(Span<const SharedPtr<const PrefabArchetype>> nested, usize index) noexcept {
    for (usize before = 0; before < index; ++before) {
        if (nested[before].Get() == nested[index].Get()) {
            return true;
        }
    }

    return false;
}

// 기준 원형과 nested 원형(같은 원형은 한 번)의 빼기 키를 스스로 센다(archetypeTexts가 빌 때).
// counted가 키를 갖고 keys는 그 주소다(counted를 미리 잡아 주소가 바뀌지 않는다).
Result<void> CountOwnKeys(const PrefabOverrideTextInput& input,
                          Array<PrefabArchetypeTexts>& counted,
                          Array<const PrefabArchetypeTexts*>& keys) noexcept {
    if (auto reserved = counted.TryReserve(1 + input.nested.Size()); !reserved) {
        return reserved;
    }

    PrefabArchetypeTexts base;
    if (auto made = GatherPrefabArchetypeTexts(*input.types, *input.names, input.archetype, base);
        !made) {
        return made;
    }

    if (auto pushed = counted.TryPushBack(Move(base)); !pushed) {
        return pushed;
    }

    for (usize index = 0; index < input.nested.Size(); ++index) {
        if (SeenBefore(input.nested, index)) {
            continue;
        }

        PrefabArchetypeTexts nested;
        if (auto made =
                GatherPrefabArchetypeTexts(*input.types, *input.names, input.nested[index], nested);
            !made) {
            return made;
        }

        if (auto pushed = counted.TryPushBack(Move(nested)); !pushed) {
            return pushed;
        }
    }

    if (auto reserved = keys.TryReserve(counted.Size()); !reserved) {
        return reserved;
    }

    for (const PrefabArchetypeTexts& archetypeKeys : counted) {
        if (auto pushed = keys.TryPushBack(&archetypeKeys); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 앞 거르기 → 펼치기 → 기준·nested 빼기 키(주어진 것 또는 스스로 셈)·펼친 원형 모으기 → 빼기다
// (입력은 검사했다).
Result<void> GatherOverrideTexts(const PrefabOverrideTextInput& input,
                                 AssetTextGatherResult& out) noexcept {
    Allocator& allocator = detail::AssetTextSourceAllocator();
    auto scan = ScanPrefabOverrideTexts(allocator, *input.set, &CountOverrideText, nullptr);
    if (!scan) {
        return Result<void>::Failure(scan.Error());
    }

    // 문구도 걷지 못한 자리도 새 객체도 없는 집합은 문구를 바꾸거나 더할 수 없다(펼치지 않는다).
    if (scan.Value().visited == 0 && scan.Value().opaque == 0 && !AddsObjects(*input.set)) {
        return Result<void>::Success();
    }

    auto expanded = ExpandPrefabOverrideSet(allocator, *input.types, input.names, input.archetype,
                                            *input.set, input.nested);
    if (!expanded) {
        return Result<void>::Failure(expanded.Error());
    }

    // 편집기 펼치기는 적용하지 못한 항목(고아·검토)을 진단으로 남기고 성공한다. 그 값은 게임에
    // 나오지 않으므로 모으지 않지만 조용히 넘기지 않는다.
    if (const usize issues = expanded.Value()->ResolveIssues().Size(); issues != 0) {
        Log::Warning(LogOverrideText,
                     "Override set {Site} of {Asset} has {Count} entries that were not applied; "
                     "texts they hold are not gathered",
                     input.site, input.asset, issues);
    }

    Array<PrefabArchetypeTexts> counted(allocator);
    Array<const PrefabArchetypeTexts*> ownKeys(allocator);
    Span<const PrefabArchetypeTexts* const> keys = input.archetypeTexts;
    if (keys.IsEmpty()) {
        if (auto made = CountOwnKeys(input, counted, ownKeys); !made) {
            return made;
        }

        keys = ownKeys.View();
    }

    AssetTextGatherResult expandedTexts;
    if (auto gathered = GatherArchetype(input, *expanded.Value(), true, expandedTexts); !gathered) {
        return gathered;
    }

    return AppendChanged(keys, expandedTexts, out);
}

} // namespace

namespace detail {

Result<void> GatherPrefabArchetypeKeyTexts(TypeRegistry& types, NamePool& names,
                                           const PrefabArchetype& archetype,
                                           AssetTextGatherResult& out) noexcept {
    PrefabOverrideTextInput keyInput;
    keyInput.types = &types;
    keyInput.names = &names;
    keyInput.asset = ArchetypeKeyAsset;
    keyInput.file = ArchetypeKeyFile;
    return GatherArchetype(keyInput, archetype, false, out);
}

} // namespace detail

Result<void> GatherPrefabOverrideTexts(const PrefabOverrideTextInput& input,
                                       AssetTextGatherResult& out) noexcept {
    if (!ValidOverrideInput(input)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto gathered = GatherOverrideTexts(input, out);
    if (!gathered) {
        Log::Error(LogOverrideText,
                   "Texts of override set {Site} of {Asset} were not gathered: "
                   "{Error}",
                   input.site, input.asset, ErrorCodeName(gathered.Error()));
    }

    return gathered;
}

} // namespace rocks
