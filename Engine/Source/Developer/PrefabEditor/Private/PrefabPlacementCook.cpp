#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabCook.h>

#include "PrefabCookShared.h"
#include "PrefabOverrideRenumber.h"
#include "PrefabPlatformValues.h"

// 레벨 배치 prefab 쿠킹이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B1·B3·B5, 추가 중첩
// 배치는 B9 6).
namespace rocks {

namespace prefab_placement_cook {

// 빠진 주소 표지다(PlacementPruner 번호 표의 0과 같다 — null).
constexpr uint32 DeadAddress = 0;
// 부모 사슬을 돌기 전 남는 추가 노드의 임시 표지다(DeadAddress가 아닌 아무 값 — 뒤에 새 번호로
// 바뀐다).
constexpr uint32 LiveAddressMark = 1;

// 레벨 쿠킹 진단으로 돌린다: prefab 쪽 진단의 asset(원인)을 related로, asset을 레벨로 둔다.
void AttributeToLevel(CookContext& context, AssetId prefab) noexcept {
    if (context.failure == nullptr || context.entry == nullptr) {
        return;
    }

    AssetDiagnostic& failure = *context.failure;
    if (!(failure.asset == context.entry->id)) {
        failure.related = failure.asset.IsNull() ? prefab : failure.asset;
        failure.asset = context.entry->id;
        return;
    }

    if (failure.related.IsNull()) {
        failure.related = prefab;
    }
}

// 뺀 항목 수다.
struct PruneCounts {
    usize values = 0;
    usize keys = 0;
    usize added = 0;
    usize typeVersions = 0;
    // EditorOnly 필드를 뺀 남는 추가 노드 record 수다.
    usize recordFields = 0;
};

// 쿠킹 원형에서 빠진 주소의 항목 빼기다(16.37.3절 B3 8). 빠진 주소는 편집기 원형 E에서 찾히고
// 쿠킹 원형 C에서 찾히지 않는 원형 주소, EditorOnly 타입 추가 노드, 부모가 빠진 추가 노드다.
// 경로가 EditorOnly 필드를 지나는 값·key 항목도 뺀다(게임 Cooked 적용이 걷어 내는 항목 — 그
// payload Soft 값이 쿠킹 의존이 되지 않게).
class PlacementPruner {
public:
    PlacementPruner(Allocator& allocator, TypeRegistry& types, const PrefabArchetype& editor,
                    const PrefabArchetype& cooked, const PrefabOverrideSet& set) noexcept
        : allocator_(allocator), types_(types), editor_(editor), cooked_(cooked), set_(set),
          nodeTypes_(allocator), nodeOf_(allocator), addedTypes_(allocator), records_(allocator),
          recordStripped_(allocator), map_(allocator) {
    }

    // 뺄 항목이 있는지 가른다(노드 타입을 읽고 번호 표를 만든다). 결과: 참이면 빠진 주소나
    // EditorOnly 필드 항목이 있다(Build가 쓴다). 오류: 주소 표가 추가 노드보다 짧음
    // InvalidArgument(Error 로그 — 7단계 검증이 먼저 막는다), FindNode의 NotFound 밖 오류, 타입
    // lease 오류(Error 로그), 할당 실패.
    Result<bool> Classify() noexcept {
        const usize archetypeNodes = set_.archetypeNodes;
        const usize total = archetypeNodes + set_.added.Size();
        if (set_.addresses.Size() < total) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Prefab {Prefab} placement overrides have an address table shorter than "
                       "their added nodes",
                       editor_.Asset().value);
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        if (!map_.TryResize(total) || !nodeOf_.TryResize(archetypeNodes)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        bool anyDead = false;
        for (usize index = 0; index < archetypeNodes; ++index) {
            nodeOf_[index] = NoNode;
            map_[index] = static_cast<uint32>(index + 1);
            auto inEditor = editor_.FindNode(set_.addresses[index]);
            if (!inEditor) {
                if (inEditor.Error() != ErrorCode::NotFound) {
                    return Result<bool>::Failure(inEditor.Error());
                }

                // 편집기에도 없는 주소는 고아다(쿠킹 검사가 판정한다).
                continue;
            }

            nodeOf_[index] = inEditor.Value();
            auto inCooked = cooked_.FindNode(set_.addresses[index]);
            if (inCooked) {
                continue;
            }

            if (inCooked.Error() != ErrorCode::NotFound) {
                return Result<bool>::Failure(inCooked.Error());
            }

            map_[index] = DeadAddress;
            anyDead = true;
        }

        if (auto read = ReadTypes(); !read) {
            return Result<bool>::Failure(read.Error());
        }

        // EditorOnly 타입 추가 노드는 빠진다(게임 Cooked 계획이 걷어 내는 노드 — 13.6.4절).
        for (usize index = 0; index < set_.added.Size(); ++index) {
            map_[archetypeNodes + index] = LiveAddressMark;
            const TypeLease& lease = addedTypes_[index];
            if (set_.added[index].kind == PrefabAddedNodeKind::Object && lease.IsValid() &&
                HasFlag(lease.Schema().flags, TypeFlags::EditorOnly)) {
                map_[archetypeNodes + index] = DeadAddress;
                anyDead = true;
            }
        }

        // 부모가 빠진 추가 노드도 빠진다(부모 사슬 — 바뀌지 않을 때까지). record 정리 전에 가려
        // 버릴 노드의 record는 읽지 않는다.
        bool changed = anyDead;
        while (changed) {
            changed = false;
            for (usize index = 0; index < set_.added.Size(); ++index) {
                const uint32 parent = set_.added[index].parent;
                uint32& self = map_[archetypeNodes + index];
                if (self != DeadAddress && parent != 0 && parent <= total &&
                    map_[parent - 1] == DeadAddress) {
                    self = DeadAddress;
                    changed = true;
                }
            }
        }

        // 남는 추가 노드 record의 EditorOnly 필드도 뺀다(그 Soft 값이 의존이 되지 않게).
        bool anyEditorOnlyPath = false;
        records_.Clear();
        if (!records_.TryReserve(set_.added.Size()) ||
            !recordStripped_.TryResize(set_.added.Size())) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < set_.added.Size(); ++index) {
            // 예약한 용량 안이라 실패하지 않는다.
            (void)records_.TryEmplaceBack(allocator_);
            recordStripped_[index] = false;
            if (map_[archetypeNodes + index] == DeadAddress) {
                continue;
            }

            auto stripped = prefab_editor_detail::StripPrefabRecordEditorOnlyFields(
                allocator_, addedTypes_[index], set_.added[index].record.View(), records_[index]);
            if (!stripped) {
                Log::Error(prefab_cook::LogPrefabCook,
                           "Prefab {Prefab} placement added node {Node} record could not be read "
                           "for editor-only fields: {Error}",
                           editor_.Asset().value, set_.addresses[archetypeNodes + index].node,
                           ErrorCodeName(stripped.Error()));
                return Result<bool>::Failure(stripped.Error());
            }

            recordStripped_[index] = stripped.Value();
            anyEditorOnlyPath = anyEditorOnlyPath || stripped.Value();
        }

        for (const PrefabValueOverride& value : set_.values) {
            anyEditorOnlyPath =
                anyEditorOnlyPath || EditorOnlyPath(value.address, value.path.View());
        }

        for (const PrefabKeyOverride& key : set_.keys) {
            anyEditorOnlyPath = anyEditorOnlyPath || EditorOnlyPath(key.address, key.path.View());
        }

        if (!anyDead && !anyEditorOnlyPath) {
            return Result<bool>::Success(false);
        }

        // 남는 추가 노드 번호를 앞으로 당긴다.
        uint32 next = static_cast<uint32>(archetypeNodes + 1);
        for (usize index = 0; index < set_.added.Size(); ++index) {
            uint32& self = map_[archetypeNodes + index];
            if (self != DeadAddress) {
                self = next++;
            }
        }

        return Result<bool>::Success(true);
    }

    // 빠진 주소의 항목을 뺀 집합을 out에 만든다(Classify가 참일 때). out은 들어올 때 빈 집합이다.
    // 결과: 참이면 만들었다, 거짓이면 믿을 수 없는 자리에 바뀔 번호가 있다(호출자가
    // PrefabOverrideNeedsReview로 실패시킨다 — Error 로그는 여기서). 오류: 타입 lease 오류, 할당
    // 실패.
    Result<bool> Build(PrefabOverrideSet& out, PruneCounts& counts) noexcept {
        const usize archetypeNodes = set_.archetypeNodes;
        out.archetypeNodes = set_.archetypeNodes;
        Allocator& setAllocator = out.addresses.GetAllocator();
        for (usize index = 0; index < set_.addresses.Size(); ++index) {
            if (index >= archetypeNodes && map_[index] == DeadAddress) {
                continue;
            }

            const PrefabNodeAddress& address = set_.addresses[index];
            PrefabNodeAddress copy(setAllocator);
            copy.node = address.node;
            if (!copy.instancePath.TryAppend(address.instancePath.View()) ||
                !out.addresses.TryPushBack(Move(copy))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 남은 값·key 항목 대상 노드 타입이다(typeVersions 행 고르기 — 모르는 타입이 있으면 다
        // 둔다).
        Array<Guid> usedTypes(allocator_);
        bool unknownType = false;
        auto noteType = [&](uint32 address) noexcept -> Result<void> {
            const TypeLease* lease = TypeOf(address);
            if (lease == nullptr) {
                unknownType = true;
                return Result<void>::Success();
            }

            const Guid type = lease->Schema().id;
            for (const Guid& seen : usedTypes) {
                if (seen == type) {
                    return Result<void>::Success();
                }
            }

            return usedTypes.TryPushBack(type);
        };

        // 항목 주소는 1..addresses 안이다(7단계 편집기 펼치기의 ValidatePrefabOverrideSet이 먼저
        // 본다) — map_ 색인이 안전하다.
        for (const PrefabValueOverride& value : set_.values) {
            if (Dead(value.address) || EditorOnlyPath(value.address, value.path.View())) {
                ++counts.values;
                continue;
            }

            PrefabValueOverride copy(setAllocator);
            copy.address = map_[value.address - 1];
            copy.wireType = value.wireType;
            if (!copy.path.TryAppend(value.path.View()) ||
                !copy.payload.TryAppend(value.payload.View())) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            // 편집기 원형에도 없는 주소(고아)의 항목은 그대로 둔다 — 9단계 쿠킹 검사가 고아로
            // 판정한다(빠진 주소 유무와 관계없이 같은 진단).
            if (Orphan(value.address)) {
                if (!out.values.TryPushBack(Move(copy))) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }

                continue;
            }

            auto safe = prefab_editor_detail::RenumberPrefabValueReferences(
                allocator_, types_, copy, TypeOf(value.address), set_.typeVersions.View(),
                map_.View());
            if (!safe) {
                return Result<bool>::Failure(safe.Error());
            }

            if (!safe.Value()) {
                Log::Error(prefab_cook::LogPrefabCook,
                           "Prefab {Prefab} placement override of node {Node} holds references "
                           "that cannot be renumbered safely; resave the level",
                           editor_.Asset().value, set_.addresses[value.address - 1].node);
                return Result<bool>::Success(false);
            }

            if (auto noted = noteType(value.address); !noted) {
                return Result<bool>::Failure(noted.Error());
            }

            if (!out.values.TryPushBack(Move(copy))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // key 값은 참조가 될 수 없다(IsPrefabKeyedMapValueKind) — 번호를 다시 쓰지 않는다.
        for (const PrefabKeyOverride& key : set_.keys) {
            if (Dead(key.address) || EditorOnlyPath(key.address, key.path.View())) {
                ++counts.keys;
                continue;
            }

            PrefabKeyOverride copy(setAllocator);
            copy.address = map_[key.address - 1];
            copy.keyKind = key.keyKind;
            copy.removed = key.removed;
            copy.valueWireType = key.valueWireType;
            if (!copy.path.TryAppend(key.path.View()) || !copy.key.TryAppend(key.key.View()) ||
                !copy.value.TryAppend(key.value.View())) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto noted = noteType(key.address); !noted) {
                return Result<bool>::Failure(noted.Error());
            }

            if (!out.keys.TryPushBack(Move(copy))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (usize index = 0; index < set_.added.Size(); ++index) {
            const uint32 address = static_cast<uint32>(archetypeNodes + index + 1);
            if (Dead(address)) {
                ++counts.added;
                continue;
            }

            const PrefabAddedNode& node = set_.added[index];
            const Span<const uint8> record =
                recordStripped_[index] ? records_[index].View() : node.record.View();
            if (recordStripped_[index]) {
                ++counts.recordFields;
            }

            PrefabAddedNode copy(setAllocator);
            copy.kind = node.kind;
            copy.parent = node.parent != 0 ? map_[node.parent - 1] : 0;
            copy.subobject = node.subobject;
            copy.type = node.type;
            copy.name = node.name;
            copy.schemaVersion = node.schemaVersion;
            copy.transform = node.transform;
            if (!copy.record.TryAppend(record) || !copy.prefab.TryAssign(node.prefab)) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            auto safe = prefab_editor_detail::RenumberPrefabRecordReferences(
                allocator_, types_, copy.record, record, map_.View());
            if (!safe) {
                return Result<bool>::Failure(safe.Error());
            }

            if (!safe.Value()) {
                Log::Error(prefab_cook::LogPrefabCook,
                           "Prefab {Prefab} placement added node {Node} holds references that "
                           "cannot be renumbered safely; resave the level",
                           editor_.Asset().value, set_.addresses[address - 1].node);
                return Result<bool>::Success(false);
            }

            if (!out.added.TryPushBack(Move(copy))) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        // 빠진 주소의 삭제 항목은 둔다(계획이 사라진 노드 삭제를 목적 달성으로 넘긴다). 추가 노드
        // 주소는 새 번호다(빠진 추가 노드의 삭제는 뺀다).
        for (const uint32 removed : set_.removed) {
            uint32 renumbered = removed;
            if (removed > archetypeNodes && removed <= map_.Size()) {
                renumbered = map_[removed - 1];
                if (renumbered == DeadAddress) {
                    continue;
                }
            }

            if (!out.removed.TryPushBack(renumbered)) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const PrefabTypeVersion& row : set_.typeVersions) {
            bool used = unknownType;
            for (const Guid& type : usedTypes) {
                used = used || type == row.type;
            }

            if (!used) {
                ++counts.typeVersions;
                continue;
            }

            if (!out.typeVersions.TryPushBack(row)) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<bool>::Success(true);
    }

private:
    // nodeOf_의 "편집기 원형에 없는 주소" 표지다.
    static constexpr uint32 NoNode = NumericLimits<uint32>::Max();

    // address(1부터)가 빠진 주소인지다.
    bool Dead(uint32 address) const noexcept {
        return address != 0 && address <= map_.Size() && map_[address - 1] == DeadAddress;
    }

    // address(1부터)가 편집기 원형에도 없는 원형 주소(고아)인지다.
    bool Orphan(uint32 address) const noexcept {
        return address != 0 && address <= set_.archetypeNodes && nodeOf_[address - 1] == NoNode;
    }

    // address 노드 타입에서 path가 EditorOnly 필드를 지나는지다. 타입을 모르면 거짓이다(9단계가
    // 판정한다).
    bool EditorOnlyPath(uint32 address, Span<const Guid> path) const noexcept {
        const TypeLease* lease = TypeOf(address);
        return lease != nullptr && prefab_editor_detail::IsPrefabEditorOnlyPath(*lease, path);
    }

    // 원형 노드 타입 표와 추가 노드 타입을 얻는다(번호 다시 쓰기·typeVersions 고르기).
    Result<void> ReadTypes() noexcept {
        if (auto read = nodeTypes_.Read(types_, editor_); !read) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Prefab {Prefab} archetype node types are not usable for placement cooking",
                       editor_.Asset().value);
            return read;
        }

        if (!addedTypes_.TryResize(set_.added.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize index = 0; index < set_.added.Size(); ++index) {
            const PrefabAddedNode& node = set_.added[index];
            auto lease = prefab_editor_detail::AcquirePrefabAddedNodeType(
                types_, node, node.parent != 0 ? TypeOf(node.parent) : nullptr);
            if (!lease) {
                Log::Error(prefab_cook::LogPrefabCook,
                           "Prefab {Prefab} placement added node {Node} type is not usable: "
                           "{Error}",
                           editor_.Asset().value, set_.addresses[set_.archetypeNodes + index].node,
                           ErrorCodeName(lease.Error()));
                return Result<void>::Failure(lease.Error());
            }

            addedTypes_[index] = Move(lease.Value());
        }

        return Result<void>::Success();
    }

    // address(1부터)의 노드 타입이다(모르면 null).
    const TypeLease* TypeOf(uint32 address) const noexcept {
        if (address == 0 || address > set_.archetypeNodes + addedTypes_.Size()) {
            return nullptr;
        }

        if (address <= set_.archetypeNodes) {
            const uint32 node = nodeOf_[address - 1];
            return node != NoNode ? &nodeTypes_.Type(node) : nullptr;
        }

        const TypeLease& lease = addedTypes_[address - set_.archetypeNodes - 1];
        return lease.IsValid() ? &lease : nullptr;
    }

    Allocator& allocator_;
    TypeRegistry& types_;
    const PrefabArchetype& editor_;
    const PrefabArchetype& cooked_;
    const PrefabOverrideSet& set_;
    prefab_editor_detail::PrefabNodeTypeTable nodeTypes_;
    // 원형 주소마다 편집기 원형 노드 번호다(NoNode = 없음).
    Array<uint32> nodeOf_;
    Array<TypeLease> addedTypes_;
    // 추가 노드마다 EditorOnly 필드를 뺀 record와 그 여부다(Classify가 채운다).
    Array<Array<uint8>> records_;
    Array<bool> recordStripped_;
    // 주소마다 새 번호다(DeadAddress = 빠짐).
    Array<uint32> map_;
};

} // namespace prefab_placement_cook

Result<void> PrefabCookProcessor::WritePlacementKey(NuggetKeyWriter& writer,
                                                    const AssetIndexEntry& level,
                                                    const AssetIndex& index) const noexcept {
    // 배치 prefab은 레벨의 Hard 의존이다(본문 Soft 값 — 14.7절). 대표 타입 거르기는 걷기가 한다.
    Array<AssetId> starts(*allocator_);
    for (const PackageDependencyEntry& dependency : level.dependencies) {
        if (dependency.kind != PackageDependencyKind::Hard) {
            continue;
        }

        if (auto pushed = starts.TryPushBack(dependency.asset); !pushed) {
            return pushed;
        }
    }

    return WriteClosureKey(writer, starts.View(), index, level.id);
}

Result<LevelStalePlacement>
PrefabCookProcessor::FindStalePlacement(CookContext& context,
                                        const InstancedStruct<>& element) const noexcept {
    LevelStalePlacement stale;
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    // 갖추지 못한 문맥과 잘못된 원소는 CookPlacement가 진단한다.
    if (types_ == nullptr || context.index == nullptr || context.dependencies == nullptr ||
        placement == nullptr || placement->prefab.asset.IsNull()) {
        return Result<LevelStalePlacement>::Success(stale);
    }

    const AssetId prefab = placement->prefab.asset;
    if (auto found = context.index->FindById(prefab); !found) {
        return found.Error() == ErrorCode::NotFound
                   ? Result<LevelStalePlacement>::Success(stale)
                   : Result<LevelStalePlacement>::Failure(found.Error());
    }

    auto prepared = PrepareSource(context, prefab);
    if (!prepared) {
        prefab_placement_cook::AttributeToLevel(context, prefab);
        return Result<LevelStalePlacement>::Failure(prepared.Error());
    }

    if (!(placement->baseRevision == prepared.Value()->editor->ResolvedRevision())) {
        stale.asset = prefab;
        stale.instance = placement->instanceGuid;
    }

    return Result<LevelStalePlacement>::Success(stale);
}

Result<void> PrefabCookProcessor::CookPlacement(CookContext& context,
                                                InstancedStruct<>& element) const noexcept {
    using prefab_cook::Fail;
    using prefab_cook::Forward;
    using prefab_placement_cook::AttributeToLevel;
    if (types_ == nullptr || context.allocator == nullptr || context.registry == nullptr ||
        context.entry == nullptr || context.index == nullptr || context.dependencies == nullptr) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} prefab placement cook needs a registered prefab cook processor "
                   "and a complete cook context",
                   context.entry != nullptr ? context.entry->id.value : Guid{});
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *context.allocator;
    const AssetId level = context.entry->id;
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement element given to the prefab placement cooker is not "
                   "a prefab placement",
                   level.value);
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 1: 빈 prefab은 로드 검증과 같은 계약 위반이다.
    const AssetId prefab = placement->prefab.asset;
    if (prefab.IsNull()) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} has no prefab; it cannot be cooked",
                   level.value, placement->instanceGuid);
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 2: 색인에 없는 prefab은 그대로 둔다(의존 분류가 MissingDependency Warning을 낸다).
    if (auto found = context.index->FindById(prefab); !found) {
        if (found.Error() != ErrorCode::NotFound) {
            return Fail(context, AssetDiagnosticCode::None, found.Error(), prefab);
        }

        Log::Debug(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} prefab {Prefab} is not in the cook index; "
                   "the placement is copied as saved",
                   level.value, placement->instanceGuid, prefab.value);
        return Result<void>::Success();
    }

    // 3: 쿠킹 원천(prefab 쿠킹과 같은 기억 — 돌려준 포인터는 다음 PrepareSource까지라 값을 옮겨
    // 둔다).
    auto prepared = PrepareSource(context, prefab);
    if (!prepared) {
        AttributeToLevel(context, prefab);
        return Result<void>::Failure(prepared.Error());
    }

    const SharedPtr<const PrefabArchetype> editor = prepared.Value()->editor;
    const SharedPtr<const PrefabArchetype> cooked = prepared.Value()->cooked;
    const ContentHash baseKey = prepared.Value()->cookedKey;

    // 3(B9 6): NestedInstance 추가 노드마다 G의 쿠킹 원천(E_G·K_G·C_G). G가 색인에 없으면 원소를
    // 그대로 둔다(게임 진단은 기준 불일치 — 여기 Warning이 G를 적는다).
    PrefabOverrideSet& set = placement->overrides;
    Array<SharedPtr<const PrefabArchetype>> editorLayers(allocator);
    Array<SharedPtr<const PrefabArchetype>> cookedLayers(allocator);
    Array<ContentHash> layerKeys(allocator);
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        const AssetId nested = node.prefab.asset;
        if (nested.IsNull()) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Level {Level} placement {Placement} of prefab {Prefab} has a nested "
                       "instance without a prefab",
                       level.value, placement->instanceGuid, prefab.value);
            return Fail(context, AssetDiagnosticCode::PrefabOverridePathInvalid,
                        ErrorCode::InvalidArgument, prefab);
        }

        if (auto found = context.index->FindById(nested); !found) {
            if (found.Error() != ErrorCode::NotFound) {
                return Fail(context, AssetDiagnosticCode::None, found.Error(), nested);
            }

            Log::Warning(
                prefab_cook::LogPrefabCook,
                "Level {Level} placement {Placement} of prefab {Prefab} adds nested prefab "
                "{Nested}, which is not in the cook index; the placement is copied as "
                "saved and the game will not spawn it",
                level.value, placement->instanceGuid, prefab.value, nested.value);
            return Result<void>::Success();
        }

        auto layer = PrepareSource(context, nested);
        if (!layer) {
            AttributeToLevel(context, nested);
            return Result<void>::Failure(layer.Error());
        }

        if (!editorLayers.TryPushBack(layer.Value()->editor) ||
            !cookedLayers.TryPushBack(layer.Value()->cooked) ||
            !layerKeys.TryPushBack(layer.Value()->cookedKey)) {
            return Fail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, prefab);
        }
    }

    // 4: 기준 키는 쿠킹 키다(게임 대조 — B4). 층 키는 NestedInstance 순서의 G 쿠킹 키다(B9 4 —
    // NestedInstance가 없으면 저장 값이 남아 있어도 비운다).
    placement->baseRevision = baseKey;
    placement->layerRevisions.Clear();
    if (!placement->layerRevisions.TryAppend(layerKeys.View())) {
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, prefab);
    }

    // 5.
    if (IsEmptyPrefabOverrideSet(set)) {
        return Result<void>::Success();
    }

    // 6(B9 6): 추가 중첩이 있으면 빠진 노드 판정·노드 타입은 층 원형 E_L·C_L로 한다(`[G, …]` 주소가
    // 같은 규칙으로 빠진다 — 모든 노드가 EditorOnly인 G는 C_L에 노드 0개 층).
    NamePool* names = context.registry->Names();
    AssetDiagnostic diagnostic;
    SharedPtr<const PrefabArchetype> editorPruneSource = editor;
    SharedPtr<const PrefabArchetype> cookedPruneSource = cooked;
    if (!editorLayers.IsEmpty()) {
        auto editorLayered = MakePrefabLayeredArchetype(allocator, *types_, names, editor, set,
                                                        editorLayers.View(), nullptr, &diagnostic);
        auto cookedLayered =
            editorLayered
                ? MakePrefabLayeredArchetype(allocator, *types_, names, cooked, set,
                                             cookedLayers.View(), nullptr, &diagnostic)
                : Result<SharedPtr<const PrefabArchetype>>::Failure(editorLayered.Error());
        if (!cookedLayered) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Level {Level} placement {Placement} of prefab {Prefab} could not build "
                       "its layered archetype for nested prefabs ({Code})",
                       level.value, placement->instanceGuid, prefab.value,
                       AssetDiagnosticName(diagnostic.code));
            (void)Forward(context, diagnostic, cookedLayered.Error());
            AttributeToLevel(context, prefab);
            return Result<void>::Failure(cookedLayered.Error());
        }

        editorPruneSource = Move(editorLayered.Value());
        cookedPruneSource = Move(cookedLayered.Value());
    }

    // 7: 편집기 검사 — 적용 진단은 Warning, EditorOnly 검증은 오류다. 같은 원형에서 플랫폼별 값도
    // 읽는다(VirtualTexture 5.4절 4).
    const StringView profileId = prefab_cook::ProfileIdOf(context);
    prefab_editor_detail::PrefabPlatformValues platform(allocator, *types_, *names, profileId);
    {
        auto expanded = ExpandPrefabOverrideSet(allocator, *types_, names, editor, set,
                                                editorLayers.View(), &diagnostic);
        if (!expanded) {
            (void)Forward(context, diagnostic, expanded.Error());
            AttributeToLevel(context, prefab);
            return Result<void>::Failure(expanded.Error());
        }

        for (const PrefabArchetypeIssue& found : expanded.Value()->ResolveIssues()) {
            Log::Warning(prefab_cook::LogPrefabCook,
                         "Level {Level} placement {Placement} of prefab {Prefab}: {Kind} {Code} "
                         "at entry {Entry}",
                         level.value, placement->instanceGuid, prefab.value,
                         prefab_cook::EntryKindName(found.issue.kind),
                         AssetDiagnosticName(found.issue.code), found.issue.entry);
        }

        if (auto collected = platform.Collect(set, *expanded.Value()); !collected) {
            return Fail(context, AssetDiagnosticCode::None, collected.Error(), prefab);
        }

        if (auto checked =
                CheckPrefabArchetypeEditorOnly(allocator, *types_, names, *expanded.Value(),
                                               &diagnostic, profileId, platform.Reads());
            !checked) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Level {Level} placement {Placement} of prefab {Prefab} breaks the "
                       "editor-only rules ({Code})",
                       level.value, placement->instanceGuid, prefab.value,
                       AssetDiagnosticName(diagnostic.code));
            (void)Forward(context, diagnostic, checked.Error());
            AttributeToLevel(context, prefab);
            return checked;
        }
    }

    if (auto applied = platform.Apply(set); !applied) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} of prefab {Prefab} has per-platform values "
                   "that could not be resolved for profile {Profile}: {Error}",
                   level.value, placement->instanceGuid, prefab.value, profileId,
                   ErrorCodeName(applied.Error()));
        return Fail(context, AssetDiagnosticCode::None, applied.Error(), prefab);
    }

    // 8: 쿠킹 원형에서 빠진 노드의 항목 빼기.
    prefab_placement_cook::PlacementPruner pruner(allocator, *types_, *editorPruneSource,
                                                  *cookedPruneSource, set);
    auto classified = pruner.Classify();
    if (!classified) {
        return Fail(context, AssetDiagnosticCode::None, classified.Error(), prefab);
    }

    PrefabOverrideSet revised(set.addresses.GetAllocator());
    prefab_placement_cook::PruneCounts counts;
    if (classified.Value()) {
        auto built = pruner.Build(revised, counts);
        if (!built) {
            return Fail(context, AssetDiagnosticCode::None, built.Error(), prefab);
        }

        if (!built.Value()) {
            return Fail(context, AssetDiagnosticCode::PrefabOverrideNeedsReview,
                        ErrorCode::InvalidArgument, prefab);
        }
    }

    const PrefabOverrideSet& checkedSet = classified.Value() ? revised : set;

    // 9: 쿠킹 검사 — 게임 spawn과 같은 적용 부품이다.
    {
        auto expanded = ExpandPrefabOverrideSet(allocator, *types_, names, cooked, checkedSet,
                                                cookedLayers.View(), &diagnostic);
        if (!expanded) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Level {Level} placement {Placement} does not apply to the cooked prefab "
                       "{Prefab} ({Code})",
                       level.value, placement->instanceGuid, prefab.value,
                       AssetDiagnosticName(diagnostic.code));
            (void)Forward(context, diagnostic, expanded.Error());
            AttributeToLevel(context, prefab);
            return Result<void>::Failure(expanded.Error());
        }
    }

    // 10.
    if (classified.Value()) {
        set = Move(revised);
        Log::Debug(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} dropped {Values} values, {Keys} keys, "
                   "{Added} added nodes and {Versions} type versions and stripped {Records} added "
                   "records for editor-only data of prefab {Prefab}",
                   level.value, placement->instanceGuid, counts.values, counts.keys, counts.added,
                   counts.typeVersions, counts.recordFields, prefab.value);
    }

    return Result<void>::Success();
}

Result<void> RegisterPrefabPlacementCooker(LevelCookProcessor& level,
                                           PrefabCookProcessor& prefab) noexcept {
    return level.AddPlacementCooker(GeneratedType<PrefabPlacement>::Id(), prefab);
}

} // namespace rocks
