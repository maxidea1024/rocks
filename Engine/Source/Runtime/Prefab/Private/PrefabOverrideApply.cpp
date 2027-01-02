#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Object/FieldValueWire.h>
#include <Object/PathKey.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Core/Text/NamePool.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Serialization/Record.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

#include "PrefabOverrideApply.h"

// override 항목 적용이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.6절·13.6.1절 PF4d1). 값 항목은
// 단위 부분 Record(MakeUnitRecord + ApplyPartialRecord), key 항목은 staged 경로 연산이다. 고아·검토
// 항목은 진단만 남기고 넘어가며, 형식 규칙 위반(소유 목록·Event·spawn이 정하는 단위·key 항목
// 규칙)은 InvalidArgument·PrefabOverridePathInvalid로 spawn을 실패시킨다.
namespace rocks::prefab_override_apply {

namespace {

constexpr LogCategory LogPrefabOverride{"Prefab"};
constexpr usize Float32Bytes = 4;
constexpr usize Float64Bytes = 8;
// 이름 겹침 접미 번호의 10진 자릿수 상한이다(uint32).
constexpr usize MaxSuffixDigits = 10;

// 실효 이름(도구 이름, 없으면 C++ 이름 — 경로 이름과 같다)이 name인 필드의 ID다. 생성 스키마라
// 늘 있다 — 없으면 Fatal(P4-D10 판정이 조용히 꺼지지 않게).
Guid FindFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Prefab override: reflected field missing from generated schema");
}

// typeVersions(TypeId 정렬)에서 type 행의 버전이다(없으면 false).
bool FindTypeVersion(Span<const PrefabTypeVersion> versions, const Guid& type,
                     uint32& version) noexcept {
    usize low = 0;
    usize high = versions.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(versions[middle].type, type)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == versions.Size() || !(versions[low].type == type)) {
        return false;
    }

    version = versions[low].version;
    return true;
}

// Map 값 payload(IsPrefabKeyedMapValueKind 종류의 정규형)를 out으로 읽는다. 정규형이 아니면
// CorruptData.
Result<void> ReadMapValue(const ValueType& type, Span<const uint8> payload,
                          FieldValue& out) noexcept {
    out.kind = type.kind;
    out.present = true;
    if (type.kind == ValueKind::Float32 || type.kind == ValueKind::Float64) {
        const usize size = type.kind == ValueKind::Float32 ? Float32Bytes : Float64Bytes;
        if (payload.Size() != size) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        ByteReader reader(payload);
        if (type.kind == ValueKind::Float32) {
            out.float32 = reader.ReadF32LE();
        } else {
            out.float64 = reader.ReadF64LE();
        }

        return Result<void>::Success();
    }

    // 나머지 종류는 PathKey 정규형과 같은 byte다(Object/PathKey.h).
    auto read = ReadPathKey(PathKey{type.kind, payload});
    if (!read) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const PathKeyValue& value = read.Value();
    out.boolean = value.boolean;
    out.unsignedInteger = value.unsignedInteger;
    out.signedInteger = value.signedInteger;
    out.guid = value.guid;
    out.type = type.kind == ValueKind::Enum ? type.type : TypeId{};
    if (type.kind == ValueKind::Utf8String) {
        return out.string.TryAssign(value.text);
    }

    return Result<void>::Success();
}

// 에디터 데이터를 뺀 빌드에서 path(최상위 필드, 그 뒤 비Atomic struct 멤버) 중 스키마에 없는 단계가
// EditorOnly 필드 ID인지다(있는 단계·그 밖의 없는 단계는 거짓).
bool MissingEditorOnlyStep(const TypeLease& lease, Span<const Guid> path) noexcept {
    StructView view{};
    for (usize step = 0; step < path.Size(); ++step) {
        const bool top = step == 0;
        const TypeSchema& owner = top ? lease.Schema() : view.Schema();
        const usize index = top ? lease.FieldIndex(path[step]) : view.FieldIndex(path[step]);
        if (index == TypeLease::NoField) {
            return IsEditorOnlyFieldId(owner, path[step]);
        }

        view = top ? lease.FieldStruct(index) : view.FieldStruct(index);
        if (view.IsEmpty() && step + 1 < path.Size()) {
            return false;
        }
    }

    return false;
}

// 원형 선언 subobject 노드의 대신 행(Docs/Design/Prefab 16.40.5절 개정 174)을 out.retyped에 채운다.
// 항목(값·key)이 있는 주소만 본다. 지금 표 형에 행이 있으면 그 행이 정하므로 넘긴다. 후보는 표 형이
// 아닌 등록 행 형 가운데 소유 필드 선언 형 T의 파생이고, 하나일 때만 대신 행이다(둘 이상·없음은
// 어느 형으로 기록했는지 가를 수 없어 지금처럼 검토다).
template <typename Locate>
Result<void> FillRetypedRows(TypeRegistry& types, Span<const OverridePlanLayer> layers,
                             const PrefabOverrideSet& set, OverridePlan& out,
                             Locate&& locate) noexcept {
    out.retyped.Clear();
    if (set.typeVersions.IsEmpty()) {
        return Result<void>::Success();
    }

    auto fill = [&](uint32 address) noexcept -> Result<void> {
        if (address == 0 || address > set.archetypeNodes ||
            out.Retyped(address).row != MissingNode) {
            return Result<void>::Success();
        }

        const uint32 node = out.nodes[address - 1];
        if (node == MissingNode) {
            return Result<void>::Success();
        }

        usize layer = 0;
        uint32 local = 0;
        locate(node, layer, local);
        const PrefabArchetype& archetype = *layers[layer].archetype;
        if (archetype.NodeInfo()[local].kind != PrefabNodeKind::ClassSubobject) {
            return Result<void>::Success();
        }

        auto resolved = ResolveArchetypeNodeTypes(types, archetype, local, archetype.NodeCount());
        if (!resolved) {
            return Result<void>::Failure(resolved.Error());
        }

        const ArchetypeNodeTypes found = resolved.Value();
        uint32 version = 0;
        if (found.type == TypeId{} || found.field == TypeId{} ||
            FindTypeVersion(set.typeVersions.View(), found.type, version)) {
            return Result<void>::Success();
        }

        RetypedRow candidate;
        usize candidates = 0;
        for (uint32 row = 0; row < set.typeVersions.Size(); ++row) {
            auto lease = types.Acquire(set.typeVersions[row].type);
            if (!lease) {
                if (lease.Error() == ErrorCode::NotFound ||
                    lease.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return Result<void>::Failure(lease.Error());
            }

            if (lease.Value().IsA(found.field)) {
                ++candidates;
                candidate = RetypedRow{row, lease.Value().Schema().version};
            }
        }

        if (candidates != 1) {
            return Result<void>::Success();
        }

        if (out.retyped.IsEmpty() && !out.retyped.TryResize(set.archetypeNodes)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out.retyped[address - 1] = candidate;
        return Result<void>::Success();
    };

    // 두 목록은 주소 순이라 같은 주소는 이어 있다 — 주소마다 한 번 본다.
    uint32 previous = 0;
    for (const PrefabValueOverride& entry : set.values) {
        if (entry.address == previous) {
            continue;
        }

        previous = entry.address;
        if (auto filled = fill(entry.address); !filled) {
            return filled;
        }
    }

    previous = 0;
    for (const PrefabKeyOverride& entry : set.keys) {
        if (entry.address == previous) {
            continue;
        }

        previous = entry.address;
        if (auto filled = fill(entry.address); !filled) {
            return filled;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<ArchetypeNodeTypes> ResolveArchetypeNodeTypes(TypeRegistry& types,
                                                     const PrefabArchetype& archetype, uint32 node,
                                                     uint32 depth) noexcept {
    using Out = Result<ArchetypeNodeTypes>;
    const PrefabArchetypeNodeType slot = archetype.NodeType(node);
    if (!(slot.type == TypeId{})) {
        return Out::Success(ArchetypeNodeTypes{slot.type, TypeId{}});
    }

    if (depth == 0 || slot.owner >= archetype.NodeCount()) {
        return Out::Success(ArchetypeNodeTypes{});
    }

    auto owner = ResolveArchetypeNodeTypes(types, archetype, slot.owner, depth - 1);
    if (!owner || owner.Value().type == TypeId{}) {
        return owner;
    }

    auto lease = types.Acquire(owner.Value().type);
    if (!lease) {
        return lease.Error() == ErrorCode::NotFound ? Out::Success(ArchetypeNodeTypes{})
                                                    : Out::Failure(lease.Error());
    }

    ArchetypeNodeTypes result;
    for (const SubobjectSchema& subobject : lease.Value().Schema().subobjects) {
        if (subobject.id == slot.subobject) {
            result.type = subobject.type;
        }
    }

    for (const FieldSchema& field : lease.Value().Schema().fields) {
        if (field.id == slot.subobject) {
            result.field = field.value.type;
        }
    }

    return Out::Success(result.type == TypeId{} ? ArchetypeNodeTypes{} : result);
}

Result<void> BuildOverridePlan(const PrefabArchetype& archetype, TypeRegistry& types,
                               const PrefabOverrideSet& set, bool cooked, OverridePlan& out,
                               AssetDiagnosticCode& rejection) noexcept {
    const OverridePlanLayer layer{&archetype, Guid{}};
    return BuildOverridePlan(Span<const OverridePlanLayer>(&layer, 1), types, set, cooked, out,
                             rejection);
}

Result<void> BuildOverridePlan(Span<const OverridePlanLayer> layers, TypeRegistry& types,
                               const PrefabOverrideSet& set, bool cooked, OverridePlan& out,
                               AssetDiagnosticCode& rejection) noexcept {
    rejection = AssetDiagnosticCode::None;
    out.set = &set;
    out.nodes.Clear();
    out.collided.Clear();
    out.skip.Clear();
    out.roots.Clear();
    out.rootGuids.Clear();
    out.added.Clear();
    out.layerStarts.Clear();

    // 층 모양은 호출자(펼치기)의 계약이다 — 어기면 크게 실패한다.
    auto contract = [](const char* what) noexcept {
        Log::Error(LogPrefabOverride, "Prefab override plan layers are malformed: {What}",
                   StringView(what));
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };

    if (layers.IsEmpty() || layers[0].archetype == nullptr || !(layers[0].attach == Guid{})) {
        return contract("the main layer is missing or attached");
    }

    // 층 l(≥ 1)의 attach는 이 집합의 NestedInstance 추가 노드 NodeGuid 하나다(층끼리 겹치지
    // 않는다).
    auto nestedAdded = [&](const Guid& guid) noexcept {
        for (uint32 index = 0; index < set.added.Size(); ++index) {
            if (set.added[index].kind == PrefabAddedNodeKind::NestedInstance &&
                set.addresses[set.archetypeNodes + index].node == guid) {
                return index;
            }
        }

        return MissingNode;
    };
    for (usize layer = 1; layer < layers.Size(); ++layer) {
        if (layers[layer].archetype == nullptr || layers[layer].attach == Guid{}) {
            return contract("a nested layer has no archetype or attach");
        }

        if (nestedAdded(layers[layer].attach) == MissingNode) {
            return contract("a nested layer attach is not a nested instance added node");
        }

        for (usize earlier = 1; earlier < layer; ++earlier) {
            if (layers[earlier].attach == layers[layer].attach) {
                return contract("two nested layers share an attach");
            }
        }
    }

    // 실효 노드 번호: 층 원형 노드를 층 순서로 이어 붙인다.
    if (!out.layerStarts.TryReserve(layers.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    uint32 total = 0;
    usize rootCount = 0;
    for (const OverridePlanLayer& layer : layers) {
        (void)out.layerStarts.TryPushBack(total);
        total += layer.archetype->NodeCount();
        rootCount += layer.archetype->Roots().Size();
    }

    out.archetypeCount = total;
    const usize rootCapacity = rootCount + set.added.Size();
    if (!out.nodes.TryReserve(set.archetypeNodes) || !out.roots.TryReserve(rootCapacity) ||
        !out.rootGuids.TryReserve(rootCapacity) || !out.added.TryReserve(set.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const PrefabArchetype& main = *layers[0].archetype;
    auto inlineLayer = [&](const Guid& guid) noexcept {
        for (const PrefabLayeredNested& entry : main.LayeredNested()) {
            if (entry.node == guid) {
                return true;
            }
        }

        return false;
    };

    // 원형 노드 주소 → 실효 노드 번호(경로 첫 원소가 추가 중첩 층이면 그 층 안 주소).
    for (uint32 index = 0; index < set.archetypeNodes; ++index) {
        const PrefabNodeAddress& address = set.addresses[index];
        Span<const Guid> path = address.instancePath.View();
        usize layer = 0;
        for (usize candidate = 1; candidate < layers.Size() && !path.IsEmpty(); ++candidate) {
            if (layers[candidate].attach == path[0]) {
                layer = candidate;
            }
        }

        if (layer != 0) {
            path = path.Mid(1);
        }

        auto found = layers[layer].archetype->FindNode(path, address.node);
        (void)out.nodes.TryPushBack(found ? out.layerStarts[layer] + found.Value() : MissingNode);
    }

    // 두 주소가 별칭으로 한 노드로 풀리면 뒤 주소의 항목을 적용하지 않는다(조용히 나중 값이 이기게
    // 두지 않는다 — Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절). 별칭 없는 원형은 주소가
    // 서로 다른 노드로 풀린다.
    bool aliased = false;
    for (const OverridePlanLayer& layer : layers) {
        aliased = aliased || layer.archetype->HasAddressAliases();
    }

    if (aliased) {
        Array<uint32> owners(out.nodes.GetAllocator());
        if (!owners.TryResize(total)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (uint32 index = 0; index < set.archetypeNodes; ++index) {
            const uint32 node = out.nodes[index];
            if (node == MissingNode) {
                continue;
            }

            if (owners[node] == 0) {
                owners[node] = index + 1;
                continue;
            }

            if (out.collided.IsEmpty() && !out.collided.TryResize(set.archetypeNodes)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            Log::Error(LogPrefabOverride,
                       "Prefab override addresses {First} and {Second} resolve to one node through "
                       "address aliases; entries of the second are not applied",
                       owners[node], index + 1);
            out.collided[index] = 1;
            out.nodes[index] = MissingNode;
        }
    }

    // 실효 노드 node의 층과 층 안 번호다.
    auto locate = [&](uint32 node, usize& layer, uint32& local) noexcept {
        layer = 0;
        while (layer + 1 < layers.Size() && out.layerStarts[layer + 1] <= node) {
            ++layer;
        }

        local = node - out.layerStarts[layer];
    };

    // 교체가 바뀐 원형 선언 subobject 노드의 대신 행(Docs/Design/Prefab 16.40.5절 개정 174).
    if (auto filled = FillRetypedRows(types, layers, set, out, locate); !filled) {
        return filled;
    }

    // 삭제 표지: 사라진 노드 삭제는 목적 달성이라 넘긴다. 선언 subobject는 소유 객체가 늘 만든다.
    if (!set.removed.IsEmpty()) {
        if (!out.skip.TryResize(total)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const uint32 address : set.removed) {
            const uint32 node = out.nodes[address - 1];
            if (node == MissingNode) {
                continue;
            }

            usize layer = 0;
            uint32 local = 0;
            locate(node, layer, local);
            if (layers[layer].archetype->NodeInfo()[local].kind == PrefabNodeKind::ClassSubobject) {
                Log::Error(LogPrefabOverride,
                           "Prefab override removes declared subobject node {Address}; remove its "
                           "owner instead",
                           address);
                rejection = AssetDiagnosticCode::PrefabRemoveNotAllowed;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out.skip[node] = 1;
        }
    }

    // 추가 노드 index의 흡수 후보 실효 노드다(Docs/Design/Prefab 16.28.7·16.29절 — out.added는
    // index 앞까지 정했다). 원형 노드를 찾을 경로는 부모 노드의 경로다: 최상위 추가 Actor는 주 층
    // 빈 경로 루트, 부모가 원형 노드·흡수한 추가 노드면 그 노드와 같은 층·경로, 선언 subobject는
    // 흡수한 소유 노드의 그 SubobjectGuid 노드(파생 NodeGuid)다. Outer와 타입은 적용이 staged
    // 객체로 대조한다(다르면 고아 — 주소 겹침 거부 대신이다).
    auto absorbCandidate = [&](uint32 index) noexcept -> uint32 {
        const PrefabAddedNode& node = set.added[index];
        const Guid& guid = set.addresses[set.archetypeNodes + index].node;
        if (node.kind == PrefabAddedNodeKind::Object && node.parent == 0) {
            auto found = main.FindNode(Span<const Guid>{}, guid);
            if (!found || main.NodeInfo()[found.Value()].kind != PrefabNodeKind::Object) {
                return MissingNode;
            }

            for (const uint32 root : main.Roots()) {
                if (root == found.Value()) {
                    return out.layerStarts[0] + root;
                }
            }

            return MissingNode;
        }

        if (node.parent == 0 || node.parent > set.addresses.Size()) {
            return MissingNode;
        }

        const uint32 parent = node.parent <= set.archetypeNodes
                                  ? out.nodes[node.parent - 1]
                                  : out.added[node.parent - set.archetypeNodes - 1].absorb;
        if (parent == MissingNode) {
            return MissingNode;
        }

        usize layer = 0;
        uint32 local = 0;
        locate(parent, layer, local);
        const PrefabArchetype& archetype = *layers[layer].archetype;
        const Span<const Guid> path = archetype.Paths()[archetype.NodePaths()[local]].path.View();
        if (node.kind == PrefabAddedNodeKind::DeclaredSubobject) {
            // 소유 노드도 흡수했을 때만이다(부모 원형 노드 아래 선언 subobject는 원형 노드다).
            if (node.parent <= set.archetypeNodes) {
                return MissingNode;
            }

            const Guid derived =
                PrefabSubobjectNodeGuid(archetype.NodeInfo()[local].node, node.subobject);
            auto found = archetype.FindNode(path, derived);
            if (!found) {
                return MissingNode;
            }

            const PrefabNodeInfo& info = archetype.NodeInfo()[found.Value()];
            return info.kind == PrefabNodeKind::ClassSubobject && info.subobject == node.subobject
                       ? out.layerStarts[layer] + found.Value()
                       : MissingNode;
        }

        // 펼치기는 묶음의 추가 노드를 부모 경로와 상관없이 그 묶음의 주 경로에 낸다(중첩 노드
        // 아래 추가 노드가 Apply·Make variant로 원형에 들어가면 부모보다 짧은 경로다 —
        // Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.6절). 그래서 부모 경로와 그
        // 접두를 깊은 것부터 본다. Outer·타입은 적용이 staged 객체로 대조한다(어긋나면 고아).
        for (usize length = path.Size() + 1; length-- > 0;) {
            auto found = archetype.FindNode(Span<const Guid>(path.Data(), length), guid);
            if (!found) {
                continue;
            }

            if (archetype.NodeInfo()[found.Value()].kind != PrefabNodeKind::Object) {
                return MissingNode;
            }

            return out.layerStarts[layer] + found.Value();
        }

        return MissingNode;
    };

    // 추가 노드 타입과 모양(13.6.3절): 부모 0인 Object는 이름 없는 Actor(추가 루트), 부모가 있는
    // Object는 이름 있는 Actor 아닌 객체다. 모르는 타입은 적용 때 고아다(모양은 이름만 본다).
    auto rejectShape = [&](uint32 index) noexcept {
        Log::Error(LogPrefabOverride,
                   "Prefab override added node {Index} has an invalid shape: a top-level added "
                   "node must be an unnamed actor and a parented one a named non-actor",
                   index);
        rejection = AssetDiagnosticCode::PrefabOverridePathInvalid;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        AddedNodePlan plan;
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            // 추가 중첩 인스턴스는 그 층이 노드다(펼치기). 층이 없으면 spawn 검사가 먼저 거부하는
            // 경우다(P6-D8) — 여기 오면 계약 위반이다.
            const Guid& guid = set.addresses[set.archetypeNodes + index].node;
            for (usize layer = 1; layer < layers.Size(); ++layer) {
                plan.layer = layers[layer].attach == guid ? static_cast<uint32>(layer) : plan.layer;
            }

            // 층을 넘긴 호출(펼치기)은 NestedInstance마다 층을 줘야 한다 — 빠지면 호출자 잘못이다.
            if (plan.layer == MissingNode && layers.Size() > 1) {
                return contract("a nested instance added node has no layer");
            }

            // 층 원형은 그 층을 이미 원형 노드로 펼쳐 두었다(spawn이 표와 집합을 맞췄다).
            if (plan.layer == MissingNode && inlineLayer(guid)) {
                plan.layer = InlineLayer;
            }

            if (plan.layer == MissingNode) {
                Log::Error(LogPrefabOverride,
                           "Prefab override added node {Index} is a nested prefab instance, which "
                           "an instance cannot apply",
                           index);
                rejection = AssetDiagnosticCode::PrefabOverridePathInvalid;
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        } else if (node.kind == PrefabAddedNodeKind::Object) {
            auto lease = types.Acquire(node.type);
            if (!lease && lease.Error() == ErrorCode::TypeMismatch) {
                Log::Error(LogPrefabOverride,
                           "Prefab override added node {Index} type is not a class", index);
                rejection = AssetDiagnosticCode::PrefabOverridePathInvalid;
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            if (!lease && lease.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(lease.Error());
            }

            if (lease) {
                plan.known = true;
                plan.actor = lease.Value().IsNativeA(NativeTypeKey<Actor>());
                plan.lease = Move(lease.Value());
            }

            const bool named = !node.name.IsNone();
            const bool top = node.parent == 0;
            if (top ? (named || (plan.known && !plan.actor)) : (!named || plan.actor)) {
                return rejectShape(index);
            }
        } else {
            // 소유 노드는 앞 추가 Object 노드다(검증 규칙).
            const AddedNodePlan& owner = out.added[node.parent - set.archetypeNodes - 1];
            if (owner.known) {
                const TypeSchema& schema = owner.lease.Schema();
                for (usize entry = 0; entry < schema.subobjects.Size() && !plan.known; ++entry) {
                    if (schema.subobjects[entry].id != node.subobject) {
                        continue;
                    }

                    auto lease = types.Acquire(schema.subobjects[entry].type);
                    if (!lease) {
                        return Result<void>::Failure(lease.Error());
                    }

                    plan.known = true;
                    plan.subobjectIndex = static_cast<uint32>(entry);
                    plan.lease = Move(lease.Value());
                }
            }
        }

        // 선언 subobject Record의 header 형이 지금 표 형과 다르면(SubobjectClass 교체가 바뀌었다 —
        // Docs/Design/Prefab 16.40.5절 개정 174) 그 Record는 이 형에 적용할 수 없다(부분 Record는
        // header 형이 객체 형과 같아야 한다). 버전이 다른 경우처럼 검토다. header를 읽지 못하면
        // 적용이 그 오류를 알린다.
        if (plan.known && node.kind == PrefabAddedNodeKind::DeclaredSubobject &&
            !node.record.IsEmpty()) {
            auto header = ReadRecordHeader(node.record.View());
            plan.retyped = header && !(header.Value().schema == plan.lease.Schema().id);
        }

        // Record 버전이 다르면 검토다(P4-D4). 선언 subobject는 소유 객체가 늘 만들어 따로 뺄 수
        // 없으므로 소유 추가 Object도 만들지 않는다(Record 없이 생성자 값만 둔 객체가 Required를
        // 어기지 않게 — 13.6.3절).
        if (plan.known && !node.record.IsEmpty() &&
            (plan.retyped || node.schemaVersion != plan.lease.Schema().version)) {
            plan.reviewed = true;
            if (node.kind == PrefabAddedNodeKind::DeclaredSubobject) {
                out.added[node.parent - set.archetypeNodes - 1].reviewed = true;
            }
        }

        // Cooked의 EditorOnly 타입 노드와 걷어 낸 노드의 자손은 걷어 낸다(13.6.4절 — 부모는 앞
        // 주소라 이미 정했다).
        if (cooked) {
            const bool parentStripped = node.parent > set.archetypeNodes &&
                                        out.added[node.parent - set.archetypeNodes - 1].stripped;
            plan.stripped = parentStripped || (plan.known && HasFlag(plan.lease.Schema().flags,
                                                                     TypeFlags::EditorOnly));
        }

        if (plan.known && !plan.stripped && !plan.reviewed) {
            plan.absorb = absorbCandidate(index);
            if (plan.absorb != MissingNode) {
                usize layer = 0;
                uint32 local = 0;
                locate(plan.absorb, layer, local);
                plan.absorbKeepsEntity =
                    layer == 0 &&
                    main.NodeEntity(local) == set.addresses[set.archetypeNodes + index].node;
            }
        }

        (void)out.added.TryPushBack(Move(plan));
    }

    // 주소 모호성(15.17절): 추가 노드 NodeGuid가 주 층 빈 경로 NodeGuid나 주 층 경로 머리와 같으면
    // 그 NodeGuid로 시작하는 주소가 어느 층인지 갈리지 않는다. 층 원형(15.29.15절)은 층 표의 G로
    // 시작하는 경로가 그 층 노드라 머리 검사에서 뺀다. 흡수 후보(16.28.7절 — Apply로 원형에 들어간
    // 추가 노드)는 그 원형 노드로 풀리므로 모호하지 않다.
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        if (out.added[index].absorb != MissingNode) {
            continue;
        }

        const Guid& guid = set.addresses[set.archetypeNodes + index].node;
        bool ambiguous = static_cast<bool>(main.FindNode(guid));
        const Span<const PrefabArchetypePath> paths = main.Paths();
        const bool inlined =
            set.added[index].kind == PrefabAddedNodeKind::NestedInstance && inlineLayer(guid);
        for (usize row = 1; row < paths.Size() && !ambiguous && !inlined; ++row) {
            ambiguous = paths[row].path[0] == guid;
        }

        if (ambiguous) {
            Log::Error(
                LogPrefabOverride,
                "Prefab override added node {Index} uses node id {NodeHigh}:{NodeLow}, which "
                "the overridden archetype already uses; addresses would be ambiguous",
                index, guid.high, guid.low);
            rejection = AssetDiagnosticCode::PrefabDuplicateNodeGuid;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 실효 루트: 루트는 Outer가 그래프 밖이라 직접 표지로만 지워진다. 층 순서대로 층 원형 루트,
    // 그다음 추가 루트 주소 순이다.
    for (usize layer = 0; layer < layers.Size(); ++layer) {
        const PrefabArchetype& archetype = *layers[layer].archetype;
        for (const uint32 root : archetype.Roots()) {
            const uint32 node = out.layerStarts[layer] + root;
            if (!out.skip.IsEmpty() && out.skip[node] != 0) {
                continue;
            }

            const Guid entity = archetype.NodeEntity(root);
            (void)out.roots.TryPushBack(node);
            (void)out.rootGuids.TryPushBack(
                layer == 0 ? entity : DerivePrefabEntityId(layers[layer].attach, entity));
        }
    }

    for (uint32 index = 0; index < set.added.Size(); ++index) {
        // 흡수 후보는 원형 루트로 이미 들어갔다.
        if (set.added[index].kind == PrefabAddedNodeKind::Object && set.added[index].parent == 0 &&
            out.added[index].known && !out.added[index].stripped && !out.added[index].reviewed &&
            out.added[index].absorb == MissingNode) {
            (void)out.roots.TryPushBack(out.archetypeCount + index);
            (void)out.rootGuids.TryPushBack(set.addresses[set.archetypeNodes + index].node);
        }
    }

    if (out.roots.IsEmpty()) {
        Log::Error(LogPrefabOverride, "Prefab override removes every root of the instance");
        rejection = AssetDiagnosticCode::PrefabRemoveNotAllowed;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

OverrideApply::OverrideApply(Allocator& allocator, ObjectRegistry& registry,
                             ObjectAccessContext access, const OverridePlan& plan,
                             Span<const PrefabNodeInfo> nodeInfo, uint32 skippedFlags, bool cooked,
                             FieldCodecHooks* requiredHooks,
                             Array<PrefabOverrideIssue>* issues) noexcept
    : allocator_(allocator), registry_(registry), access_(access), plan_(plan), info_(nodeInfo),
      skippedFlags_(skippedFlags), rejectStale_(cooked),
      editorFlags_(cooked ? static_cast<uint32>(FieldFlags::EditorOnly) : 0u),
      requiredHooks_(requiredHooks), sink_(issues), local_(allocator), pending_(allocator),
      added_(allocator), created_(allocator), effective_(allocator), absorbed_(allocator),
      addedSubobjects_(allocator), issueNodes_(allocator), unapplied_(allocator),
      suffixes_(allocator), roots_(allocator), bodyReported_(allocator) {
    if (sink_ == nullptr) {
        sink_ = &local_;
    }

    entityGuidField_ = FindFieldId(GeneratedType<Actor>::Schema().fields, "entityGuid");
    attachParentField_ =
        FindFieldId(GeneratedType<SceneComponent>::Schema().fields, "attachParent");
}

void OverrideApply::LogLocalIssues(AssetId asset) const noexcept {
    if (sink_ != &local_) {
        return;
    }

    LogPrefabOverrideIssues(asset, local_.View());
}

Guid OverrideApply::NodeGuid(usize node) const noexcept {
    if (node < info_.Size()) {
        return info_[node].node;
    }

    return plan_.set->addresses[plan_.set->archetypeNodes + (node - info_.Size())].node;
}

Result<void> OverrideApply::AddBodyIssue(usize node) noexcept {
    const usize count = info_.Size() + plan_.set->added.Size();
    if (node >= count) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (bodyReported_.IsEmpty()) {
        if (auto resized = bodyReported_.TryResize(count); !resized) {
            return resized;
        }
    }

    if (bodyReported_[node] != 0) {
        return Result<void>::Success();
    }

    PrefabOverrideIssue issue;
    issue.code = AssetDiagnosticCode::PrefabReferenceToRemovedNode;
    issue.kind = PrefabOverrideEntryKind::Removed;
    issue.entry = PrefabOverrideBodyEntry;
    issue.node = NodeGuid(node);
    if (auto pushed = PushIssue(issue, static_cast<uint32>(node)); !pushed) {
        return pushed;
    }

    bodyReported_[node] = 1;
    return Result<void>::Success();
}

Span<const ObjectHandle> OverrideApply::AddedSubobjects(uint32 index) const noexcept {
    if (index >= addedSubobjects_.Size()) {
        return {};
    }

    const CreatedRange range = addedSubobjects_[index];
    return created_.View().Slice(range.start, range.count);
}

uint32 OverrideApply::EffectiveOf(uint32 address) const noexcept {
    const uint32 archetypeNodes = plan_.set->archetypeNodes;
    if (address > archetypeNodes) {
        const uint32 index = address - archetypeNodes - 1;
        return index < absorbed_.Size() && absorbed_[index] != MissingNode
                   ? absorbed_[index]
                   : plan_.archetypeCount + index;
    }

    return plan_.nodes[address - 1];
}

ObjectHandle OverrideApply::AddedObject(uint32 index) const noexcept {
    if (index < absorbed_.Size() && absorbed_[index] != MissingNode) {
        return nodes_[absorbed_[index]];
    }

    return index < added_.Size() ? added_[index] : ObjectHandle{};
}

Result<void> OverrideApply::PushIssue(const PrefabOverrideIssue& issue, uint32 node) noexcept {
    PrefabOverrideIssue placed = issue;
    // 원형 노드는 그 경로 번호, 추가 노드는 0(그 집합 층), 원형에 없는 주소는 PrefabIssueNoPath다.
    // 번호 표가 없으면(펼치기) 0이다.
    if (nodePaths_.IsEmpty()) {
        placed.path = 0;
    } else if (node == MissingNode) {
        placed.path = PrefabIssueNoPath;
    } else {
        placed.path = node < nodePaths_.Size() ? nodePaths_[node] : 0;
    }

    if (!sink_->TryPushBack(placed) || !issueNodes_.TryPushBack(node)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::ReportBodyReferences(const PrefabGraphStage& stage,
                                                 uint32 layer) noexcept {
    // 층 본문 노드 수 = 그 층 원형 노드 수다(원형 계약 — 다르면 호출자 잘못이다).
    if (layer >= plan_.layerStarts.Size() || stage.NodeCount() != plan_.LayerCount(layer)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 start = plan_.layerStarts[layer];
    for (uint32 node = 0; node < stage.NodeCount(); ++node) {
        auto removed = stage.RemovedReferences(node);
        if (!removed) {
            return Result<void>::Failure(removed.Error());
        }

        if (removed.Value() == 0) {
            continue;
        }

        if (auto added = AddBodyIssue(start + node); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::ApplyStaged(ConstructionContext& transaction,
                                        Span<const ObjectHandle> nodes) noexcept {
    if (nodes.Size() != plan_.archetypeCount || info_.Size() != plan_.archetypeCount) {
        Log::Error(LogPrefabOverride,
                   "Prefab override apply was given {Nodes} staged nodes and {Info} node info "
                   "entries for a plan of {Count} archetype nodes",
                   nodes.Size(), info_.Size(), plan_.archetypeCount);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Run(transaction, nodes);
}

Result<void> OverrideApply::AfterApply(ConstructionContext& transaction,
                                       Span<const ObjectHandle> nodes, void* user) noexcept {
    return static_cast<OverrideApply*>(user)->Run(transaction, nodes);
}

Result<void> OverrideApply::Run(ConstructionContext& transaction,
                                Span<const ObjectHandle> nodes) noexcept {
    nodes_ = nodes;
    const PrefabOverrideSet& set = *plan_.set;
    // 1. 추가 노드 생성과 Record(13.6.3절) → 2. 값 항목 → 3. key 항목 → 4. 추가 노드 Required.
    // 추가 노드는 InstanceAdded 출처이고(14.4절) 끝나면 앞 출처(PrefabNode)로 되돌린다 — 같은
    // 트랜잭션의 다음 인스턴스 Stage가 PrefabNode를 받는다.
    // 별칭 겹침으로 비운 주소의 삭제 항목은 적용하지 않았다(사라진 노드 삭제와 달리 목적 달성이
    // 아니다 — 16.32.6절).
    for (uint32 index = 0; index < set.removed.Size(); ++index) {
        if (!plan_.Collided(set.removed[index])) {
            continue;
        }

        if (auto added =
                AddIssue(AssetDiagnosticCode::PrefabAliasCollision,
                         EntryRef{PrefabOverrideEntryKind::Removed, index}, set.removed[index]);
            !added) {
            return added;
        }
    }

    const ObjectOrigin previous = transaction.CreationOrigin();
    if (auto origin = transaction.SetCreationOrigin(ObjectOrigin::InstanceAdded); !origin) {
        return origin;
    }

    auto created = CreateAdded(transaction);
    (void)transaction.SetCreationOrigin(previous);
    if (!created) {
        return created;
    }

    if (auto recorded = ApplyAddedRecords(transaction); !recorded) {
        return recorded;
    }

    if (!set.values.IsEmpty()) {
        if (auto collected = CollectTopRoots(transaction); !collected) {
            return collected;
        }
    }

    for (uint32 index = 0; index < set.values.Size(); ++index) {
        if (auto applied = ApplyValue(transaction, index); !applied) {
            return applied;
        }
    }

    for (uint32 index = 0; index < set.keys.Size(); ++index) {
        if (auto applied = ApplyKey(transaction, index); !applied) {
            return applied;
        }
    }

    // Required 검사 대상은 만든 객체와 흡수한 원형 노드다(Record를 그 노드에 적용했다 — 16.29.8절).
    Array<ObjectHandle> required(allocator_);
    if (!required.TryAppend(created_.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 absorbed : absorbed_) {
        if (absorbed != MissingNode && !required.TryPushBack(nodes_[absorbed])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!required.IsEmpty()) {
        FieldDecodePolicy policy;
        policy.skippedFlags = skippedFlags_ | editorFlags_;
        if (auto checked = CheckStagedRequired(allocator_, transaction, required.View(), policy,
                                               requiredHooks_);
            !checked) {
            return checked;
        }
    }

    // 실효 노드 = 원형 Stage 노드 + 추가 노드다.
    effective_.Clear();
    if (!effective_.TryReserve(nodes.Size() + added_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    (void)effective_.TryAppend(nodes);
    (void)effective_.TryAppend(added_.View());
    return Result<void>::Success();
}

ObjectHandle OverrideApply::HandleOf(uint32 address) const noexcept {
    const PrefabOverrideSet& set = *plan_.set;
    if (address > set.archetypeNodes) {
        return AddedObject(address - set.archetypeNodes - 1);
    }

    const uint32 node = plan_.nodes[address - 1];
    return node == MissingNode ? ObjectHandle{} : nodes_[node];
}

Result<void> OverrideApply::ChooseName(ConstructionContext& transaction, ObjectHandle outer,
                                       uint32 index, String& name) noexcept {
    const PrefabAddedNode& node = plan_.set->added[index];
    NamePool* names = registry_.Names();
    if (names == nullptr) {
        // 이름 있는 노드를 담는 World는 이름 pool이 있어야 한다(엔진 World는 늘 있다 — 계약 위반).
        platform::Fatal("Prefab override: added node has a name but the world has no name pool");
    }

    auto lease = names->Acquire(node.name);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (auto assigned = name.TryAssign(lease.Value().View()); !assigned) {
        return assigned;
    }

    // 이름이 비었으면 쓴다(공개 전 객체 포함 — Create의 이름 충돌은 트랜잭션을 고정하므로 먼저
    // 본다). 형식 위반은 항목 규칙 위반이다.
    auto taken = [&]() noexcept -> Result<bool> {
        auto found = transaction.FindChild(outer, name.View());
        if (found) {
            return Result<bool>::Success(true);
        }

        if (found.Error() == ErrorCode::NotFound) {
            return Result<bool>::Success(false);
        }

        if (found.Error() == ErrorCode::InvalidArgument) {
            Log::Error(LogPrefabOverride, "Prefab override added node {Index} name is not valid",
                       index);
            failure_ = AssetDiagnosticCode::PrefabOverridePathInvalid;
            return Result<bool>::Failure(ErrorCode::InvalidArgument);
        }

        return Result<bool>::Failure(found.Error());
    };

    auto first = taken();
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (!first.Value()) {
        return Result<void>::Success();
    }

    // 겹치면 처음 빈 <이름>_<n>(n = 1부터)이다. 같은 부모·이름의 다음 후보를 기억해 앞서 고른
    // 접미 다음부터 본다(고른 접미까지는 모두 쓰였고 spawn 중 비지 않는다 — 결과는 처음부터 찾은
    // 것과 같고 같은 이름 k개가 FindChild k² 번이 되지 않는다). 형제 수보다 많이 돌 수 없다.
    const StringView base = lease.Value().View();
    const uint32 address = plan_.set->archetypeNodes + index + 1;
    const Guid key{(static_cast<uint64>(node.parent) << 32) | node.name.number, node.name.id};
    const uint32* remembered = suffixes_.Find(key);
    for (uint32 suffix = remembered != nullptr ? *remembered : 1; suffix != 0; ++suffix) {
        char digits[MaxSuffixDigits];
        usize length = 0;
        for (uint32 rest = suffix; rest != 0; rest /= 10) {
            digits[length++] = static_cast<char>('0' + rest % 10);
        }

        char reversed[MaxSuffixDigits + 1];
        reversed[0] = '_';
        for (usize digit = 0; digit < length; ++digit) {
            reversed[digit + 1] = digits[length - 1 - digit];
        }

        if (auto assigned = name.TryAssign(base); !assigned) {
            return assigned;
        }

        if (auto appended = name.TryAppend(StringView(reversed, length + 1)); !appended) {
            return appended;
        }

        auto used = taken();
        if (!used) {
            return Result<void>::Failure(used.Error());
        }

        if (!used.Value()) {
            if (auto kept = suffixes_.InsertOrAssign(key, suffix + 1); !kept) {
                return Result<void>::Failure(kept.Error());
            }

            return AddIssue(AssetDiagnosticCode::PrefabNodeNameConflict,
                            EntryRef{PrefabOverrideEntryKind::Added, index}, address);
        }
    }

    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> OverrideApply::CreateAdded(ConstructionContext& transaction) noexcept {
    const PrefabOverrideSet& set = *plan_.set;
    added_.Clear();
    created_.Clear();
    addedSubobjects_.Clear();
    suffixes_.Clear();
    absorbed_.Clear();
    if (!added_.TryResize(set.added.Size()) || !addedSubobjects_.TryResize(set.added.Size()) ||
        !absorbed_.TryReserve(set.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set.added.Size(); ++index) {
        (void)absorbed_.TryPushBack(MissingNode);
    }

    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        const AddedNodePlan& plan = plan_.added[index];
        const EntryRef entry{PrefabOverrideEntryKind::Added, index};
        const uint32 address = set.archetypeNodes + index + 1;
        // Cooked에서 걷어 낸 노드는 진단 없이 만들지 않는다(13.6.4절). 추가 중첩 인스턴스는 그
        // 층이 노드다(객체가 없다 — 15.16절).
        if (plan.stripped || node.kind == PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        // 검토 노드는 만들지 않는다(대응이 정했다 — 원형 노드와 달리 남기지 않는다, 자손은 부모
        // 없음).
        if (plan.reviewed) {
            if (auto added =
                    AddIssue(AssetDiagnosticCode::PrefabOverrideNeedsReview, entry, address);
                !added) {
                return added;
            }

            continue;
        }

        // 부모가 사라졌거나 지웠거나 만들지 않았으면 만들지 않는다(그 자손도 같다).
        const ObjectHandle parent = node.parent == 0 ? ObjectHandle{} : HandleOf(node.parent);
        if (node.parent != 0 && parent.IsNull()) {
            // 부모 주소가 별칭 겹침으로 비었으면 겹침 진단이다(16.32.6절).
            const AssetDiagnosticCode code =
                plan_.Collided(node.parent) ? AssetDiagnosticCode::PrefabAliasCollision
                                            : AssetDiagnosticCode::PrefabAddedNodeParentMissing;
            if (auto added = AddIssue(code, entry, address); !added) {
                return added;
            }

            continue;
        }

        if (!plan.known) {
            if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
                !added) {
                return added;
            }

            continue;
        }

        // 흡수(Docs/Design/Prefab 16.28.7·16.29절): Apply로 원형에 들어간 노드면 만들지 않고 그
        // 원형 노드에 Record를 적용한다(ApplyAddedRecords). Outer(부모 노드 — 최상위는 계획이 원형
        // 루트로 맞췄다)나 타입이 다르면(같은 NodeGuid의 다른 노드) 고아로 둔다.
        if (plan.absorb != MissingNode) {
            const ObjectHandle target = nodes_[plan.absorb];
            bool same = false;
            if (!target.IsNull()) {
                auto type = transaction.AcquireType(target);
                if (!type) {
                    return Result<void>::Failure(type.Error());
                }

                same = type.Value().Schema().id == plan.lease.Schema().id;
            }

            if (same && node.parent != 0) {
                auto outer = transaction.GetOuter(target);
                if (!outer) {
                    return Result<void>::Failure(outer.Error());
                }

                same = outer.Value() == parent;
            }

            if (same) {
                absorbed_[index] = plan.absorb;
            } else if (plan.absorbKeepsEntity) {
                // 고아인데 Entity는 같은 주소의 원형 노드 것이다 — 그 값을 가리키던 참조는 이제
                // 다른 노드(원형 노드)로 풀린다(16.29.8절).
                Log::Warning(LogPrefabOverride,
                             "Prefab added node {Node} cannot be absorbed into the archetype node "
                             "with the same id; references to it now resolve to that node",
                             set.addresses[set.archetypeNodes + index].node);
            }

            if (auto added = AddIssue(same ? AssetDiagnosticCode::PrefabAddedNodeAbsorbed
                                           : AssetDiagnosticCode::PrefabOverrideOrphaned,
                                      entry, address);
                !added) {
                return added;
            }

            // 중첩 경로·층에 흡수하면 노드 Entity가 바뀐다 — 옛 Entity 참조는 지워진다(16.29.8절).
            // SoftEntityId는 Actor Entity와 그 아래 이름 경로라 Actor일 때만 참조가
            // 바뀐다(비Actor는 소유 Actor·이름이 그대로다 — 19-Pf7c2Apply.ko.md PF7c2c2). 지금은
            // Actor 흡수 후보가 주 층 빈 경로 root뿐이라 이 분기에 닿지 않는다. PF7c3(안쪽 목표에
            // 최상위 Actor 올림)이 흡수 후보를 넓힐 때 쓰는 자리다.
            if (same && !plan.absorbKeepsEntity && plan.actor) {
                if (auto added = AddIssue(AssetDiagnosticCode::PrefabAddedNodeAddressChanged, entry,
                                          address);
                    !added) {
                    return added;
                }
            }

            continue;
        }

        if (node.kind == PrefabAddedNodeKind::DeclaredSubobject) {
            // 소유 추가 노드를 만들 때 instancing이 이미 만들었다 — 묶기만 한다.
            auto declared = transaction.DeclaredSubobject(parent, plan.subobjectIndex);
            if (!declared) {
                return Result<void>::Failure(declared.Error());
            }

            added_[index] = declared.Value();
            continue;
        }

        String name(allocator_);
        if (node.parent != 0) {
            if (auto chosen = ChooseName(transaction, parent, index, name); !chosen) {
                return chosen;
            }
        }

        auto created = transaction.Create<Object>(plan.lease.Schema().id, parent, name.View());
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        ObjectHandle declared[MaxClassSubobjects];
        auto made = transaction.CreateDeclaredSubobjects(
            created.Value(), Span<ObjectHandle>(declared, MaxClassSubobjects));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        // Required 검사 대상은 만든 객체 전부다(선언 subobject는 노드로 묶지 않아도 만들어졌다).
        addedSubobjects_[index] = CreatedRange{static_cast<uint32>(created_.Size() + 1),
                                               static_cast<uint32>(made.Value())};
        if (!created_.TryPushBack(created.Value()) ||
            !created_.TryAppend(Span<const ObjectHandle>(declared, made.Value()))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // Actor 아래 추가 Component는 그 Actor 소유 목록 끝에 붙는다(Record는 소유 목록을 담지
        // 않는다 — P4-D9). Component가 아닌 Inner는 Outer만 Actor다.
        if (!parent.IsNull() && plan.lease.IsNativeA(NativeTypeKey<Component>())) {
            auto owner = transaction.AcquireType(parent);
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            if (owner.Value().IsNativeA(NativeTypeKey<Actor>())) {
                if (auto appended = transaction.AppendToSubobjectList(parent, created.Value());
                    !appended) {
                    return appended;
                }
            }
        }

        added_[index] = created.Value();
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::ApplyRecordResult(Result<void> applied, EntryRef entry, uint32 address,
                                              const char* what) noexcept {
    if (applied) {
        // 참조 진단은 항목마다 하나이고 node는 참조를 담은 노드다(13.6.1절 — 가리킨 노드가
        // 아니다).
        if (!pending_.IsEmpty()) {
            return AddIssue(AssetDiagnosticCode::PrefabReferenceToRemovedNode, entry, address);
        }

        return applied;
    }

    switch (applied.Error()) {
    case ErrorCode::NotFound:
        return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
    case ErrorCode::TypeMismatch:
        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, address);
    case ErrorCode::InvalidArgument:
    case ErrorCode::Unsupported:
        Log::Error(LogPrefabOverride,
                   "Prefab override {What} entry {Entry} cannot be applied to its object",
                   StringView(what), entry.index);
        return Reject(applied.Error(), AssetDiagnosticCode::PrefabOverridePathInvalid);
    default:
        return applied;
    }
}

Result<void> OverrideApply::ApplyAddedRecords(ConstructionContext& transaction) noexcept {
    const PrefabOverrideSet& set = *plan_.set;
    PartialRecordReferences references;
    references.resolve = &OverrideApply::ResolveReference;
    references.user = this;
    PartialRecordOptions options;
    options.limits = MakePrefabGraphLimits();
    options.policy.skippedFlags = skippedFlags_ | editorFlags_;
    // 추가 루트 Actor의 root component다(그 Actor Record를 쓴 뒤 모은다).
    HashSet<ObjectHandle> rootComponents(allocator_);
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        // 흡수한 노드도 그 원형 노드에 Record를 적용한다(16.28.7절 — 추가 Record는 전부 Record라
        // 만들 때와 같은 값이 된다).
        const ObjectHandle object = AddedObject(index);
        const PrefabAddedNode& node = set.added[index];
        const EntryRef entry{PrefabOverrideEntryKind::Added, index};
        const uint32 address = set.archetypeNodes + index + 1;
        if (object.IsNull()) {
            continue;
        }

        // 추가 루트 부착은 spawn이 정한다(P4-D10): 추가 루트 root component의 Record에 부착
        // 부모가 있으면 값 항목과 같이 규칙 위반이다. relativeTransform은 prefab 공간 값이라 받는다
        // (PF5d3 — 편입이 그 뒤 굽거나 앵커를 둔다, Docs/Design/Prefab 14.6절). 추가 루트 Actor는
        // 그 Component보다 앞 주소라 Record(rootComponent)를 이미 썼다.
        if (!node.record.IsEmpty() && rootComponents.Contains(object)) {
            RecordUnit unit;
            bool found = false;
            if (auto read = FindRecordUnit(allocator_, node.record.View(),
                                           Span<const Guid>(&attachParentField_, 1), unit, found);
                !read) {
                return read;
            }

            if (found) {
                Log::Error(LogPrefabOverride,
                           "Prefab override added node {Index} record attaches the root of an "
                           "added root actor, which spawn decides",
                           index);
                return Reject(ErrorCode::InvalidArgument,
                              AssetDiagnosticCode::PrefabOverridePathInvalid);
            }
        }

        if (!node.record.IsEmpty()) {
            current_ = entry;
            pending_.Clear();
            if (auto result =
                    ApplyRecordResult(ApplyPartialRecord(allocator_, transaction, object,
                                                         node.record.View(), references, options),
                                      entry, address, "added node");
                !result) {
                return result;
            }
        }

        if (node.parent == 0 && plan_.added[index].actor) {
            auto actor = transaction.Get<Actor>(object);
            if (!actor) {
                return Result<void>::Failure(actor.Error());
            }

            const ObjectHandle root = actor.Value()->RootComponent();
            if (!root.IsNull()) {
                if (auto kept = rootComponents.Add(root); !kept) {
                    return Result<void>::Failure(kept.Error());
                }
            }
        }
    }

    // 추가 Actor의 entityGuid = NodeGuid다(P4-D10 — Remap이 찾는다, Record 값보다 뒤).
    const PathStep step{entityGuidField_};
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        if (added_[index].IsNull() || !plan_.added[index].actor) {
            continue;
        }

        FieldValue guid(allocator_);
        guid.kind = ValueKind::Guid;
        guid.present = true;
        guid.guid = set.addresses[set.archetypeNodes + index].node;
        if (auto written =
                PathWrite(registry_, access_, PathTarget::Staged(transaction, added_[index]),
                          PropertyPath{Span<const PathStep>(&step, 1)}, guid);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::AddIssue(AssetDiagnosticCode code, EntryRef entry,
                                     uint32 address) noexcept {
    // 별칭 겹침으로 비운 뒤 주소의 고아는 겹침 진단이다(16.32.6절).
    if (code == AssetDiagnosticCode::PrefabOverrideOrphaned && plan_.Collided(address)) {
        code = AssetDiagnosticCode::PrefabAliasCollision;
    }

    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = entry.kind;
    issue.entry = entry.index;
    issue.node = plan_.set->addresses[address - 1].node;
    if (auto pushed = PushIssue(issue, EffectiveOf(address)); !pushed) {
        return pushed;
    }

    // Cooked는 고아·검토를 spawn 실패로 바꾼다(13.6.4절 — 진단은 붙인 뒤다). 고치기(이름 겹침)·
    // 경고(참조)는 진단만이다.
    const bool rejected = IsPrefabCookedRejectedIssue(code);
    // 같은 묶음이 적용하지 못한 항목 표다(16.6절 — 수집이 옮긴다). 자손 추가 노드·검토 노드의
    // 자손은 저마다 진단을 받으므로 같은 항목이 두 번 올 수 있다(표는 집합). 노드를 만든 추가
    // 항목의 Record 실패(사라진 필드·형식 불일치)는 넣지 않는다 — 노드가 있어 수집이 그 노드를
    // 다시 찍으므로 옮길 항목이 아니다(실패한 멤버는 잃는다, 16.13절 결정).
    // 흡수한 추가 항목도 노드가 있다(그 원형 노드 — 수집이 원형 노드로 다시 찍는다).
    const bool createdAdded =
        entry.kind == PrefabOverrideEntryKind::Added && !AddedObject(entry.index).IsNull();
    if (rejected && !createdAdded) {
        const PrefabOverrideEntryRef ref{entry.kind, entry.index};
        usize at = unapplied_.Size();
        while (at > 0 && ref < unapplied_[at - 1]) {
            --at;
        }

        if (at == 0 || !(unapplied_[at - 1] == ref)) {
            if (auto inserted = unapplied_.TryInsert(ref, at); !inserted) {
                return inserted;
            }
        }
    }

    if (rejectStale_ && rejected) {
        Log::Error(LogPrefabOverride,
                   "Prefab override entry {Entry} (kind {Kind}) is orphaned or needs review "
                   "(diagnostic {Code}); a cooked spawn rejects it",
                   entry.index, static_cast<uint32>(entry.kind), static_cast<uint32>(code));
        return Reject(ErrorCode::InvalidArgument, code);
    }

    return Result<void>::Success();
}

Result<void> OverrideApply::Reject(ErrorCode error, AssetDiagnosticCode code) noexcept {
    failure_ = code;
    return Result<void>::Failure(error);
}

Result<ObjectHandle> OverrideApply::Target(ConstructionContext& transaction, uint32 address,
                                           EntryRef entry, TypeLease& lease) noexcept {
    // 0. Cooked에서 걷어 낸 추가 노드를 겨눈 항목은 진단 없이 넘긴다(13.6.4절).
    const PrefabOverrideSet& set = *plan_.set;
    if (address > set.archetypeNodes && plan_.added[address - set.archetypeNodes - 1].stripped) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    // 1. 주소 → 지금 노드(원형 노드 또는 만든 추가 노드 — 없으면 고아).
    const ObjectHandle target = HandleOf(address);
    if (target.IsNull()) {
        if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, address);
            !added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    // 2. 타입 버전(검토 노드 — P4-D4). 대상 타입 행이 없으면 기록 뒤 노드 타입이 바뀐 것이다
    // (typeVersions는 타입별이라 노드별 기록 타입을 모른다) — 버전이 다른 것과 같이 검토다.
    auto acquired = transaction.AcquireType(target);
    if (!acquired) {
        return Result<ObjectHandle>::Failure(acquired.Error());
    }

    // 원형 선언 subobject 노드의 표 형에 행이 없으면 대신 행이 정한다(교체가 바뀌었다 — Docs/
    // Design/Prefab 16.40.5절 개정 174). 항목은 지금 객체에 필드 ID로 적용한다(lease는 지금 형).
    uint32 version = 0;
    uint32 current = acquired.Value().Schema().version;
    bool known =
        FindTypeVersion(plan_.set->typeVersions.View(), acquired.Value().Schema().id, version);
    if (const RetypedRow retyped = plan_.Retyped(address); !known && retyped.row != MissingNode) {
        known = true;
        version = plan_.set->typeVersions[retyped.row].version;
        current = retyped.version;
    }

    if (!known || version != current) {
        if (auto added = AddIssue(AssetDiagnosticCode::PrefabOverrideNeedsReview, entry, address);
            !added) {
            return Result<ObjectHandle>::Failure(added.Error());
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    lease = Move(acquired.Value());
    return Result<ObjectHandle>::Success(target);
}

bool OverrideApply::SpawnOwnedUnit(ObjectHandle node, Span<const Guid> path) const noexcept {
    if (path[0] == entityGuidField_) {
        return true;
    }

    // 최상위 root의 부착 부모는 spawn이 정한다(P4-D10). relativeTransform은 prefab 공간 값이라
    // override 단위다(PF5d3 — 편입이 그 뒤 굽거나 앵커를 둔다, Docs/Design/Prefab 14.6절).
    if (!(path[0] == attachParentField_)) {
        return false;
    }

    return roots_.Contains(node);
}

Result<void> OverrideApply::CollectTopRoots(ConstructionContext& transaction) noexcept {
    // 최상위 root = 인스턴스 Actor의 root component 중 원형 상태(값 항목 적용 전 staged)에서 부착
    // 부모가 없는 것(Prefab 12.6절·13.6.1절 — 원형 안 부착은 원형 안 부모라 부모가 없으면 구간
    // 밖이다). 항목이 부착을 바꿔도 판정은 그대로다(수집 13.7.1절과 같은 원형 기준 — 항목 순서와
    // 무관). 추가 노드도 본다(추가 루트 Actor의 root도 spawn이 배치한다 — P4-D10).
    const Span<const ObjectHandle> groups[] = {nodes_, added_.View()};
    for (const Span<const ObjectHandle> group : groups) {
        for (const ObjectHandle candidate : group) {
            if (candidate.IsNull()) {
                continue;
            }

            auto actor = transaction.Get<Actor>(candidate);
            if (!actor || actor.Value()->RootComponent().IsNull()) {
                continue;
            }

            const ObjectHandle root = actor.Value()->RootComponent();
            const PathStep step{attachParentField_};
            FieldValue parent(allocator_);
            if (auto read = PathRead(registry_, access_, PathTarget::Staged(transaction, root),
                                     PropertyPath{Span<const PathStep>(&step, 1)}, parent);
                !read) {
                return read;
            }

            if (!parent.reference.IsNull()) {
                continue;
            }

            if (auto added = roots_.Add(root); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> OverrideApply::ResolveReference(uint32 wire, bool, void* user) noexcept {
    auto& self = *static_cast<OverrideApply*>(user);
    const PrefabOverrideSet& set = *self.plan_.set;
    if (wire > set.addresses.Size()) {
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    const ObjectHandle target = self.HandleOf(wire);
    if (target.IsNull()) {
        // 사라진 노드를 가리킨다 — null로 쓰고 진단한다(3.7절). 진단은 항목이 적용된 뒤에
        // 확정한다(고아가 된 항목에는 쓰지 않은 참조의 진단을 남기지 않는다).
        if (!self.pending_.TryPushBack(wire)) {
            return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    return Result<ObjectHandle>::Success(target);
}

Result<void> OverrideApply::ApplyValue(ConstructionContext& transaction, uint32 index) noexcept {
    const PrefabValueOverride& value = plan_.set->values[index];
    const EntryRef entry{PrefabOverrideEntryKind::Value, index};
    TypeLease lease;
    auto target = Target(transaction, value.address, entry, lease);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().IsNull()) {
        return Result<void>::Success();
    }

    if (SpawnOwnedUnit(target.Value(), value.path.View())) {
        Log::Error(LogPrefabOverride,
                   "Prefab override value entry {Entry} writes a unit that spawn decides", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    auto unit = MakeUnitRecord(allocator_, lease, value.path.View(), value.wireType,
                               value.payload.View(), skippedFlags_ | editorFlags_);
    if (!unit) {
        switch (unit.Error()) {
        case ErrorCode::NotFound:
            return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, value.address);
        case ErrorCode::TypeMismatch:
            return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, value.address);
        case ErrorCode::InvalidArgument:
            Log::Error(LogPrefabOverride,
                       "Prefab override value entry {Entry} path is not an override unit", index);
            return Reject(ErrorCode::InvalidArgument,
                          AssetDiagnosticCode::PrefabOverridePathInvalid);
        default:
            return Result<void>::Failure(unit.Error());
        }
    }

    if (unit.Value().skipped) {
        // EditorOnly 경로(Cooked 또는 에디터 데이터를 뺀 빌드)는 진단 없이 넘긴다(13.6.4절).
        if ((unit.Value().flags & skippedFlags_) == 0) {
            return Result<void>::Success();
        }

        // 복제 제외 필드다(P4-D10 — spawn은 생성자 값을 쓴다).
        Log::Error(LogPrefabOverride,
                   "Prefab override value entry {Entry} writes a field that spawn skips", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    PartialRecordReferences references;
    references.resolve = &OverrideApply::ResolveReference;
    references.user = this;
    PartialRecordOptions options;
    options.limits = MakePrefabGraphLimits();
    options.policy.skippedFlags = skippedFlags_ | editorFlags_;
    current_ = entry;
    pending_.Clear();
    return ApplyRecordResult(ApplyPartialRecord(allocator_, transaction, target.Value(),
                                                unit.Value().record.View(), references, options),
                             entry, value.address, "value");
}

Result<void> OverrideApply::ApplyKey(ConstructionContext& transaction, uint32 index) noexcept {
    const PrefabKeyOverride& key = plan_.set->keys[index];
    const EntryRef entry{PrefabOverrideEntryKind::Key, index};
    TypeLease lease;
    auto target = Target(transaction, key.address, entry, lease);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (target.Value().IsNull()) {
        return Result<void>::Success();
    }

    // 경로 = 사슬 + 마지막 단계의 key(검증이 사슬 길이를 MaxPropertyPathSteps로 묶었다).
    PathStep steps[MaxPropertyPathSteps];
    const usize count = key.path.Size();
    for (usize step = 0; step < count; ++step) {
        steps[step] = PathStep{key.path[step]};
    }

    const PathTarget staged = PathTarget::Staged(transaction, target.Value());
    auto rejectKey = [&]() noexcept {
        Log::Error(LogPrefabOverride,
                   "Prefab override key entry {Entry} does not target a keyed set or map", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    };

    // 끝 필드를 key 단계 없이 먼저 푼다(Set·Map이 아닌 필드도 규칙 위반으로 거부한다 — key 단계를
    // 붙이면 모양 불일치 TypeMismatch가 된다).
    PathFieldChain chain;
    if (auto resolved = ResolvePathFields(registry_, access_, staged,
                                          PropertyPath{Span<const PathStep>(steps, count)}, chain);
        !resolved) {
        switch (resolved.Error()) {
        case ErrorCode::NotFound:
            // 에디터 데이터를 뺀 빌드의 EditorOnly 단계는 고아가 아니라 걷어 냄이다(13.6.4절).
            if (MissingEditorOnlyStep(lease, key.path.View())) {
                return Result<void>::Success();
            }

            return AddIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, entry, key.address);
        case ErrorCode::TypeMismatch:
            return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, key.address);
        default:
            return Result<void>::Failure(resolved.Error());
        }
    }

    // 단위 합법성은 값 항목(MakeUnitRecord)과 같다: 사슬 위 Event·Transient 필드, spawn이 건너뛰는
    // 플래그(경로 위 플래그의 합)는 규칙 위반이다(P4-D10).
    uint32 flags = 0;
    for (usize step = 0; step < chain.count; ++step) {
        const FieldSchema& link = *chain.fields[step];
        flags |= link.flags;
        if (IsEventField(link) || HasFlag(link.flags, FieldFlags::Transient)) {
            Log::Error(LogPrefabOverride,
                       "Prefab override key entry {Entry} targets an event or transient field",
                       index);
            return Reject(ErrorCode::InvalidArgument,
                          AssetDiagnosticCode::PrefabOverridePathInvalid);
        }
    }

    if ((flags & skippedFlags_) != 0) {
        Log::Error(LogPrefabOverride,
                   "Prefab override key entry {Entry} targets a field that spawn skips", index);
        return Reject(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    // Cooked의 EditorOnly 사슬은 진단 없이 넘긴다(13.6.4절).
    if ((flags & editorFlags_) != 0) {
        return Result<void>::Success();
    }

    const FieldSchema& field = *chain.fields[chain.count - 1];
    const bool set = field.value.kind == ValueKind::Set;
    if (!IsPrefabKeyField(field)) {
        return rejectKey();
    }

    steps[count - 1].selector = PathSelector::Key;
    const PathKey keys[] = {{static_cast<ValueKind>(key.keyKind), key.key.View()}};
    const PropertyPath path{Span<const PathStep>(steps, count), Span<const PathKey>(keys)};

    // 결과 분류: 경로 연산의 key 종류 불일치는 고아, 그 밖은 spawn 실패다.
    auto classify = [&](Result<void> done) noexcept -> Result<void> {
        if (done || done.Error() != ErrorCode::TypeMismatch) {
            return done;
        }

        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, key.address);
    };

    if (key.removed) {
        auto erased = PathEraseKey(registry_, access_, staged, path);
        if (!erased && erased.Error() == ErrorCode::NotFound) {
            // 이미 없다 — 목적 달성(3.7절).
            return Result<void>::Success();
        }

        return classify(Move(erased));
    }

    if (set) {
        if (key.valueWireType != 0) {
            return rejectKey();
        }

        auto inserted = PathInsertKey(registry_, access_, staged, path);
        return classify(inserted ? Result<void>::Success()
                                 : Result<void>::Failure(inserted.Error()));
    }

    if (key.valueWireType == 0) {
        return rejectKey();
    }

    auto wire = detail::FieldWireType(field.element.kind, 0);
    if (!wire || wire.Value() != key.valueWireType) {
        return AddIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, entry, key.address);
    }

    FieldValue value(allocator_);
    if (auto read = ReadMapValue(field.element, key.value.View(), value); !read) {
        return read;
    }

    return classify(PathWrite(registry_, access_, staged, path, value));
}

Result<void> SpawnRequiredHooks::Report(const FieldDiagnostic& diagnostic) noexcept {
    if (diagnostic.kind == FieldDiagnosticKind::RequiredMissing) {
        if (partial != nullptr && partial->LeftEmpty(diagnostic)) {
            return Result<void>::Success();
        }

        if (emptiedRequired) {
            Log::Warning(
                LogPrefabOverride,
                "Prefab spawn left a required reference empty in node {Node}; its class no "
                "longer declares the part it pointed to, and the prefab cannot be saved "
                "or cooked until it is set",
                diagnostic.objectIndex);
            return Result<void>::Success();
        }

        Log::Error(LogPrefabOverride, "Prefab spawn left a required reference empty in node {Node}",
                   diagnostic.objectIndex);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (diagnostic.kind == FieldDiagnosticKind::RetypedField ||
        diagnostic.kind == FieldDiagnosticKind::UnknownStructType) {
        ++retypedFields;
    }

    return Result<void>::Success();
}

} // namespace rocks::prefab_override_apply
