#include "PrefabPlacementShape.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ClassDefaults.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>

#include "PrefabCookShared.h"
#include "PrefabOverrideRenumber.h"
#include "PrefabPlatformValues.h"

namespace rocks::prefab_cook {

namespace {

// 빠진 주소 표지다(PlacementPruner 번호 표의 0과 같다 — null).
constexpr uint32 DeadAddress = 0;
// 부모 사슬을 돌기 전 남는 추가 노드의 임시 표지다(DeadAddress가 아닌 아무 값 — 뒤에 새 번호로
// 바뀐다).
constexpr uint32 LiveAddressMark = 1;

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
    Result<bool> Build(PrefabOverrideSet& out, PlacementPruneCounts& counts) noexcept {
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

// 실패 진단을 채운다. 아래 호출이 이미 채운 진단은 둔다.
Result<void> ShapeFail(const PlacementShapeInput& input, PlacementShapeReport& report,
                       AssetDiagnostic& failure, const char* step, ErrorCode error,
                       AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    report.failedStep = step;
    if (code != AssetDiagnosticCode::None && error != ErrorCode::OutOfMemory) {
        failure.code = code;
    }

    failure.error = error;
    if (failure.asset.IsNull()) {
        failure.asset = input.base.editor->Asset();
    }

    return Result<void>::Failure(error);
}

// 원형 둘을 층마다 나눠 담는다(원형을 받는 함수의 모양).
struct LayerArchetypes {
    explicit LayerArchetypes(Allocator& allocator) noexcept : editor(allocator), cooked(allocator) {
    }

    Array<SharedPtr<const PrefabArchetype>> editor;
    Array<SharedPtr<const PrefabArchetype>> cooked;
};

} // namespace

Result<void> ShapePlacement(const PlacementShapeInput& input, PrefabPlacement& placement,
                            PlacementShapeReport& report, AssetDiagnostic& failure) noexcept {
    report = PlacementShapeReport{};
    failure = AssetDiagnostic{};
    Allocator& allocator = input.allocator;
    TypeRegistry& types = input.types;
    NamePool* names = &input.names;
    PrefabOverrideSet& set = placement.overrides;
    usize nested = 0;
    for (const PrefabAddedNode& node : set.added) {
        nested += node.kind == PrefabAddedNodeKind::NestedInstance ? 1 : 0;
    }

    if (nested != input.layers.Size()) {
        return ShapeFail(input, report, failure, "nested prefabs", ErrorCode::InvalidArgument);
    }

    // 기준 키는 쿠킹 키다(게임 대조 — B4). 층 키는 NestedInstance 순서의 쿠킹 키다(B9 4 —
    // NestedInstance가 없으면 저장 값이 남아 있어도 비운다). NestedInstance는 부모도 타입도 없어
    // (ValidatePrefabOverrideSet) 아래의 EditorOnly 정리가 빼지 않으므로 수가 늘 맞는다.
    LayerArchetypes layers(allocator);
    placement.baseRevision = input.base.cookedKey;
    placement.layerRevisions.Clear();
    for (const PlacementSource& layer : input.layers) {
        if (!placement.layerRevisions.TryPushBack(layer.cookedKey) ||
            !layers.editor.TryPushBack(layer.editor) || !layers.cooked.TryPushBack(layer.cooked)) {
            return ShapeFail(input, report, failure, "nested prefabs", ErrorCode::OutOfMemory);
        }
    }

    if (IsEmptyPrefabOverrideSet(set)) {
        return Result<void>::Success();
    }

    // 추가 중첩이 있으면 빠진 노드 판정과 노드 타입은 층 원형으로 본다(`[G, …]` 주소가 같은
    // 규칙으로 빠진다 — 모든 노드가 EditorOnly인 G는 쿠킹 층에 노드가 없다, B9 6).
    SharedPtr<const PrefabArchetype> editorPruneSource = input.base.editor;
    SharedPtr<const PrefabArchetype> cookedPruneSource = input.base.cooked;
    if (!input.layers.IsEmpty()) {
        auto editorLayered =
            MakePrefabLayeredArchetype(allocator, types, names, input.base.editor, set,
                                       layers.editor.View(), nullptr, &failure);
        if (!editorLayered) {
            return ShapeFail(input, report, failure, "layered archetype", editorLayered.Error());
        }

        auto cookedLayered =
            MakePrefabLayeredArchetype(allocator, types, names, input.base.cooked, set,
                                       layers.cooked.View(), nullptr, &failure);
        if (!cookedLayered) {
            return ShapeFail(input, report, failure, "layered archetype", cookedLayered.Error());
        }

        editorPruneSource = Move(editorLayered.Value());
        cookedPruneSource = Move(cookedLayered.Value());
    }

    // 편집기 원형에 적용해 진단을 얻고 EditorOnly 규칙을 본다. 같은 원형에서 플랫폼별 값도
    // 읽는다(VirtualTexture 5.4절 4).
    prefab_editor_detail::PrefabPlatformValues platform(allocator, types, *names, input.profileId);
    auto expanded = ExpandPrefabOverrideSet(allocator, types, names, input.base.editor, set,
                                            layers.editor.View(), &failure);
    if (!expanded) {
        return ShapeFail(input, report, failure, "editor overrides", expanded.Error());
    }

    report.expanded = Move(expanded.Value());
    if (auto collected = platform.Collect(set, *report.expanded); !collected) {
        return ShapeFail(input, report, failure, "per-platform values", collected.Error());
    }

    if (auto checked = CheckPrefabArchetypeEditorOnly(allocator, types, names, *report.expanded,
                                                      &failure, input.profileId, platform.Reads());
        !checked) {
        return ShapeFail(input, report, failure, "editor-only rules", checked.Error());
    }

    if (auto applied = platform.Apply(set); !applied) {
        return ShapeFail(input, report, failure, "per-platform values", applied.Error());
    }

    PlacementPruner pruner(allocator, types, *editorPruneSource, *cookedPruneSource, set);
    auto classified = pruner.Classify();
    if (!classified) {
        return ShapeFail(input, report, failure, "editor-only data", classified.Error());
    }

    if (!classified.Value()) {
        return Result<void>::Success();
    }

    PrefabOverrideSet revised(set.addresses.GetAllocator());
    auto built = pruner.Build(revised, report.counts);
    if (!built) {
        return ShapeFail(input, report, failure, "editor-only data", built.Error());
    }

    if (!built.Value()) {
        return ShapeFail(input, report, failure, "override references", ErrorCode::InvalidArgument,
                         AssetDiagnosticCode::PrefabOverrideNeedsReview);
    }

    report.counts.pruned = true;
    set = Move(revised);
    return Result<void>::Success();
}

} // namespace rocks::prefab_cook
