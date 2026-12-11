#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "PrefabInPlaceUpdate.h"
#include "PrefabRevertPlanner.h"

// 원형 전파의 제자리 갱신이다(Docs/Design/Prefab/16-Pf7bInPlace.ko.md 16.24절 PF7b).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabInPlace{"Prefab"};

bool BytesLess(Span<const uint8> left, Span<const uint8> right) noexcept {
    const usize count = left.Size() < right.Size() ? left.Size() : right.Size();
    for (usize index = 0; index < count; ++index) {
        if (left[index] != right[index]) {
            return left[index] < right[index];
        }
    }

    return left.Size() < right.Size();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return !BytesLess(left, right) && !BytesLess(right, left);
}

// prefix가 path의 접두(같음 포함)인지다.
bool IsPathPrefix(Span<const Guid> prefix, Span<const Guid> path) noexcept {
    if (prefix.Size() > path.Size()) {
        return false;
    }

    for (usize index = 0; index < prefix.Size(); ++index) {
        if (!(prefix[index] == path[index])) {
            return false;
        }
    }

    return true;
}

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 필드 ID다. 생성 스키마라 늘 있다 — 없으면 Fatal.
Guid InPlaceFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Prefab in-place update: reflected field missing from generated schema");
}

// 다시 spawn을 고른 까닭이다(Debug 로그 문구 — 16.24.6절).
constexpr StringView ReasonShape = "the node table or the path rows changed (C1/C2)";
constexpr StringView ReasonBodyIssue = "the instance has state the capture only diagnoses (C4)";
constexpr StringView ReasonFrame = "an anchored root has another anchor frame (C4)";
constexpr StringView ReasonAddressCount = "the captured set has another archetype node count (C1)";
constexpr StringView ReasonEvent = "an event binding changed in the archetype (C3)";
constexpr StringView ReasonMissing = "a changed unit has no value in the next archetype (C3)";
constexpr StringView ReasonWholeKeyed =
    "a keyed field changed as a whole while the instance overrides some keys (C3)";
constexpr StringView ReasonSpawnField = "a changed unit is a field that spawn sets (C3)";
constexpr StringView ReasonTopRoot =
    "a changed unit is the attachment or the unanchored transform of a top-level root (C3)";
constexpr StringView ReasonUnplannable =
    "a changed unit is a structure field or a value that cannot be written in place (C3)";

// 노드마다 A·B 차이를 찾아 S가 덮지 않는 단위를 계획한다(16.24.3절).
class InPlaceDiff {
public:
    InPlaceDiff(Allocator& allocator, World& world, const PrefabArchetype& before,
                const PrefabArchetype& after, const PrefabOverrideSet& current,
                const PrefabInstanceRecord& record, AssetId asset) noexcept
        : allocator_(allocator), before_(before), current_(current), record_(record), asset_(asset),
          planner_(allocator, world, after, record.instanceGuid, record.nodes.View()),
          beforeTable_(allocator), beforeIndex_(allocator), afterIndex_(allocator),
          baseIndex_(allocator), diffKeys_(allocator) {
        entityGuidField_ = InPlaceFieldId(GeneratedType<Actor>::Schema().fields, "entityGuid");
    }

    // 모든 노드를 계획한다. 참이면 쓸 수 있고, 거짓이면 다시 spawn이다(까닭은 Debug 로그).
    Result<bool> Plan() noexcept;

    prefab_editor_detail::PrefabRevertPlanner& Planner() noexcept {
        return planner_;
    }

private:
    Result<void> PlanNode(usize node) noexcept;
    Result<void> CompareEvents() noexcept;
    static Result<void> VisitUnit(Span<const Guid> unit, void* user) noexcept;
    Result<void> CompareUnit(Span<const Guid> unit) noexcept;
    Result<void> CompareKeys(Span<const Guid> unit, const FieldSchema& field,
                             const RecordUnit& before, const RecordUnit& after) noexcept;
    // 원형 A·B의 단위 값이다(본문 색인 → 노드 기준 색인 — 기준은 C1로 둘이 같다).
    Result<void> Read(RecordUnitIndex& body, Span<const Guid> unit, RecordUnit& value,
                      bool& found) noexcept;
    // S 값 항목이 unit을 덮는지다(항목 경로가 unit의 접두 — key 필드 통째 항목도).
    bool Covered(Span<const Guid> unit) const noexcept;
    // S key 항목이 (field, key)를 덮는지다(컨테이너 동등 규칙 SamePathKey).
    bool KeyCovered(const Guid& field, const PathKey& key) const noexcept;
    // S가 field에 key 항목을 하나라도 두었는지다.
    bool HasKeyEntries(const Guid& field) const noexcept;
    Result<void> PlanChanged(Span<const Guid> unit, const FieldSchema& field,
                             const PathKey* key) noexcept;
    void Reject(StringView reason) noexcept;

    Allocator& allocator_;
    const PrefabArchetype& before_;
    const PrefabOverrideSet& current_;
    const PrefabInstanceRecord& record_;
    AssetId asset_{};
    prefab_editor_detail::PrefabRevertPlanner planner_;
    Array<GraphNodeTableEntry> beforeTable_;
    RecordUnitIndex beforeIndex_;
    RecordUnitIndex afterIndex_;
    RecordUnitIndex baseIndex_;
    Array<Span<const uint8>> diffKeys_;
    Guid entityGuidField_;
    // 지금 노드와 그 스키마, 단위 순서 커서다.
    usize node_ = 0;
    const TypeSchema* schema_ = nullptr;
    usize fieldCursor_ = 0;
    // 지금 노드 주소(번호 node_ + 1)의 S 값·key 항목 범위다.
    usize valuesBegin_ = 0;
    usize valuesEnd_ = 0;
    usize keysBegin_ = 0;
    usize keysEnd_ = 0;
    bool rejected_ = false;
};

void InPlaceDiff::Reject(StringView reason) noexcept {
    if (rejected_) {
        return;
    }

    rejected_ = true;
    Log::Debug(LogPrefabInPlace,
               "Prefab {Prefab} instance {Instance} is respawned instead of updated in place: "
               "{Reason} (node {Node})",
               asset_.value, record_.instanceGuid, reason, node_);
}

Result<bool> InPlaceDiff::Plan() noexcept {
    if (auto begun = planner_.Begin(); !begun) {
        return Result<bool>::Failure(begun.Error());
    }

    if (auto read =
            ReadGraphNodeTable(allocator_, before_.Body(), MakePrefabGraphLimits(), beforeTable_);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    const usize count = planner_.NodeCount();
    // 모양 판정(C1)을 지났으므로 두 NodeTable 길이는 같다.
    if (beforeTable_.Size() != count || current_.archetypeNodes != count) {
        Reject(ReasonAddressCount);
        return Result<bool>::Success(false);
    }

    // S 항목은 (주소, 경로) 순이다 — 노드 순서로 범위를 앞으로만 옮긴다.
    const Span<const PrefabValueOverride> values = current_.values.View();
    const Span<const PrefabKeyOverride> keys = current_.keys.View();
    usize valueCursor = 0;
    usize keyCursor = 0;
    for (usize node = 0; node < count; ++node) {
        const uint32 address = static_cast<uint32>(node + 1);
        while (valueCursor < values.Size() && values[valueCursor].address < address) {
            ++valueCursor;
        }

        valuesBegin_ = valueCursor;
        while (valueCursor < values.Size() && values[valueCursor].address == address) {
            ++valueCursor;
        }

        valuesEnd_ = valueCursor;
        while (keyCursor < keys.Size() && keys[keyCursor].address < address) {
            ++keyCursor;
        }

        keysBegin_ = keyCursor;
        while (keyCursor < keys.Size() && keys[keyCursor].address == address) {
            ++keyCursor;
        }

        keysEnd_ = keyCursor;
        // 지운 노드(그 Outer 자손·만들지 않은 노드 포함)는 건너뛴다.
        if (!planner_.Alive(node)) {
            continue;
        }

        if (auto planned = PlanNode(node); !planned) {
            return Result<bool>::Failure(planned.Error());
        }

        if (rejected_) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

Result<void> InPlaceDiff::PlanNode(usize node) noexcept {
    node_ = node;
    schema_ = &planner_.NodeType(node).Schema();
    fieldCursor_ = 0;
    auto baseline = planner_.Baseline(node);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    if (auto opened = baseIndex_.Open(baseline.Value().present ? baseline.Value().record
                                                               : Span<const uint8>());
        !opened) {
        return opened;
    }

    if (auto opened = beforeIndex_.Open(beforeTable_[node].record); !opened) {
        return opened;
    }

    if (auto opened = afterIndex_.Open(planner_.Entry(node).record); !opened) {
        return opened;
    }

    if (auto events = CompareEvents(); !events || rejected_) {
        return events;
    }

    return ForEachOverrideUnit(planner_.NodeType(node), &InPlaceDiff::VisitUnit, this);
}

Result<void> InPlaceDiff::Read(RecordUnitIndex& body, Span<const Guid> unit, RecordUnit& value,
                               bool& found) noexcept {
    if (auto read = body.Find(unit, value, found); !read || found) {
        return read;
    }

    return baseIndex_.Find(unit, value, found);
}

Result<void> InPlaceDiff::CompareEvents() noexcept {
    // Event 필드는 override 단위가 아니다(ForEachOverrideUnit이 건너뛴다) — 원형 연결이 바뀌면
    // 제자리로 쓰지 않는다(다시 spawn이 연결을 다시 만든다).
    for (const FieldSchema& field : schema_->fields) {
        if (!IsEventField(field)) {
            continue;
        }

        const Guid unit[] = {field.id};
        RecordUnit before;
        RecordUnit after;
        bool hasBefore = false;
        bool hasAfter = false;
        if (auto read = Read(beforeIndex_, unit, before, hasBefore); !read) {
            return read;
        }

        if (auto read = Read(afterIndex_, unit, after, hasAfter); !read) {
            return read;
        }

        if (hasBefore != hasAfter || (hasBefore && (before.wireType != after.wireType ||
                                                    !SameBytes(before.payload, after.payload)))) {
            Reject(ReasonEvent);
            return Result<void>::Success();
        }
    }

    return Result<void>::Success();
}

Result<void> InPlaceDiff::VisitUnit(Span<const Guid> unit, void* user) noexcept {
    return static_cast<InPlaceDiff*>(user)->CompareUnit(unit);
}

Result<void> InPlaceDiff::CompareUnit(Span<const Guid> unit) noexcept {
    if (rejected_) {
        return Result<void>::Success();
    }

    // 단위는 스키마 필드 순서로 온다 — 최상위 필드를 앞으로만 찾는다.
    const Span<const FieldSchema> fields = schema_->fields;
    while (fieldCursor_ < fields.Size() && !(fields[fieldCursor_].id == unit[0])) {
        ++fieldCursor_;
    }

    if (fieldCursor_ == fields.Size()) {
        platform::Fatal("Prefab in-place update: override unit outside the schema field order");
    }

    // spawn이 정하는 값은 차이에서 뺀다(복제 제외, 소유 목록, Actor entityGuid — C1이 노드·선언
    // subobject를 이미 맞췄다).
    const FieldSchema& field = fields[fieldCursor_];
    const bool actor = planner_.NodeType(node_).IsNativeA(NativeTypeKey<Actor>());
    if ((field.flags & PrefabSpawnSkippedFlags) != 0 || field.id == schema_->subobjectListField ||
        (actor && field.id == entityGuidField_)) {
        return Result<void>::Success();
    }

    RecordUnit before;
    RecordUnit after;
    bool hasBefore = false;
    bool hasAfter = false;
    if (auto read = Read(beforeIndex_, unit, before, hasBefore); !read) {
        return read;
    }

    if (auto read = Read(afterIndex_, unit, after, hasAfter); !read) {
        return read;
    }

    if (!hasAfter) {
        if (hasBefore) {
            Reject(ReasonMissing);
        }

        return Result<void>::Success();
    }

    const bool sameWire = hasBefore && before.wireType == after.wireType;
    if (sameWire && SameBytes(before.payload, after.payload)) {
        return Result<void>::Success();
    }

    const bool keyed = unit.Size() == 1 && IsPrefabKeyField(field);
    if (keyed && sameWire) {
        return CompareKeys(unit, field, before, after);
    }

    // S가 덮으면 지금 값이 다시 spawn 값이다 — 쓰지 않는다.
    if (Covered(unit)) {
        return Result<void>::Success();
    }

    // key 필드 통째 차이 위에 인스턴스 key 항목이 있으면 통째로 쓰면 그 key를 잃는다.
    if (keyed && HasKeyEntries(field.id)) {
        Reject(ReasonWholeKeyed);
        return Result<void>::Success();
    }

    return PlanChanged(unit, field, nullptr);
}

Result<void> InPlaceDiff::CompareKeys(Span<const Guid> unit, const FieldSchema& field,
                                      const RecordUnit& before, const RecordUnit& after) noexcept {
    // key 필드를 통째로 기록한 S 값 항목은 그 필드의 key 차이를 모두 덮는다.
    if (Covered(unit)) {
        return Result<void>::Success();
    }

    KeyedEntries left(allocator_);
    if (auto read = ReadKeyedEntries(before.wireType, before.payload, left); !read) {
        return read;
    }

    KeyedEntries right(allocator_);
    if (auto read = ReadKeyedEntries(after.wireType, after.payload, right); !read) {
        return read;
    }

    // key byte 순으로 맞춰 걷는다(수집 CompareKeys와 같다 — 순서만 다르면 차이가 없다).
    auto byKey = [](const KeyedEntry& a, const KeyedEntry& b) noexcept {
        return BytesLess(a.key, b.key);
    };
    left.entries.Sort(byKey);
    right.entries.Sort(byKey);
    const bool set = field.value.kind == ValueKind::Set;
    const ValueKind keyKind = set ? field.element.kind : field.key.kind;
    diffKeys_.Clear();
    usize a = 0;
    usize b = 0;
    while (a < left.entries.Size() || b < right.entries.Size()) {
        const bool takeBefore =
            b == right.entries.Size() ||
            (a < left.entries.Size() && BytesLess(left.entries[a].key, right.entries[b].key));
        const bool takeAfter =
            a == left.entries.Size() ||
            (b < right.entries.Size() && BytesLess(right.entries[b].key, left.entries[a].key));
        Span<const uint8> changed{};
        if (takeBefore) {
            changed = left.entries[a++].key;
        } else if (takeAfter) {
            changed = right.entries[b++].key;
        } else {
            const KeyedEntry& old = left.entries[a++];
            const KeyedEntry& next = right.entries[b++];
            if (set || SameBytes(old.value, next.value)) {
                continue;
            }

            changed = next.key;
        }

        // 같은 컨테이너 key(Name 대소문자 변형)는 계획 하나다 — key 단계 계획이 기준 key byte로
        // 지우고 넣는다.
        bool repeated = false;
        for (const Span<const uint8> held : diffKeys_) {
            repeated =
                repeated || detail::SamePathKey(PathKey{keyKind, held}, PathKey{keyKind, changed});
        }

        if (repeated) {
            continue;
        }

        if (auto pushed = diffKeys_.TryPushBack(changed); !pushed) {
            return pushed;
        }
    }

    for (const Span<const uint8> changed : diffKeys_) {
        const PathKey key{keyKind, changed};
        if (KeyCovered(field.id, key)) {
            continue;
        }

        if (auto planned = PlanChanged(unit, field, &key); !planned || rejected_) {
            return planned;
        }
    }

    return Result<void>::Success();
}

bool InPlaceDiff::Covered(Span<const Guid> unit) const noexcept {
    for (usize index = valuesBegin_; index < valuesEnd_; ++index) {
        if (IsPathPrefix(current_.values[index].path.View(), unit)) {
            return true;
        }
    }

    return false;
}

bool InPlaceDiff::KeyCovered(const Guid& field, const PathKey& key) const noexcept {
    for (usize index = keysBegin_; index < keysEnd_; ++index) {
        const PrefabKeyOverride& entry = current_.keys[index];
        if (entry.path.Size() != 1 || !(entry.path[0] == field)) {
            continue;
        }

        const PathKey held{static_cast<ValueKind>(entry.keyKind), entry.key.View()};
        if (detail::SamePathKey(held, key)) {
            return true;
        }
    }

    return false;
}

bool InPlaceDiff::HasKeyEntries(const Guid& field) const noexcept {
    for (usize index = keysBegin_; index < keysEnd_; ++index) {
        const PrefabKeyOverride& entry = current_.keys[index];
        if (entry.path.Size() == 1 && entry.path[0] == field) {
            return true;
        }
    }

    return false;
}

Result<void> InPlaceDiff::PlanChanged(Span<const Guid> unit, const FieldSchema& field,
                                      const PathKey* key) noexcept {
    using prefab_editor_detail::PrefabRevertRejection;

    PrefabRevertRejection rejection = PrefabRevertRejection::None;
    if (auto checked = planner_.CheckUnit(node_, field, rejection); !checked) {
        if (rejection == PrefabRevertRejection::None) {
            return checked;
        }

        Reject(rejection == PrefabRevertRejection::TopRoot ? ReasonTopRoot : ReasonSpawnField);
        return Result<void>::Success();
    }

    const Span<const PathKey> keys =
        key != nullptr ? Span<const PathKey>(key, 1) : Span<const PathKey>();
    if (auto planned = planner_.PlanUnit(node_, unit, keys, rejection); !planned) {
        if (rejection == PrefabRevertRejection::None) {
            return planned;
        }

        Reject(ReasonUnplannable);
    }

    return Result<void>::Success();
}

} // namespace

Result<PrefabInPlaceOutcome>
UpdatePrefabInstanceInPlace(PrefabRespawnPrepared& prepared,
                            const SharedPtr<const PrefabArchetype>& next, AssetId asset) noexcept {
    using Out = Result<PrefabInPlaceOutcome>;
    PrefabWorld& prefabs = *prepared.prefabs;
    World& world = *prepared.world;
    Allocator& allocator = prefabs.GetAllocator();
    const PrefabInstanceRecord* record = prefabs.FindInstance(prepared.id);
    if (record == nullptr || record->archetype.Get() == nullptr || next.Get() == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    const PrefabArchetype& before = *record->archetype;
    auto respawn = [&](StringView reason) noexcept {
        Log::Debug(LogPrefabInPlace,
                   "Prefab {Prefab} instance {Instance} is respawned instead of updated in place: "
                   "{Reason}",
                   asset.value, record->instanceGuid, reason);
        return Out::Success(PrefabInPlaceOutcome::Respawn);
    };

    // C1·C2: 같은 노드 모양.
    auto same = SamePrefabArchetypeShape(allocator, before, *next);
    if (!same) {
        return Out::Failure(same.Error());
    }

    if (!same.Value()) {
        return respawn(ReasonShape);
    }

    // C4: S가 인스턴스 상태를 다 담았다(수집이 진단만 하고 기록하지 못한 상태가 없다).
    for (const PrefabOverrideIssue& issue : prepared.captureIssues) {
        if (issue.entry == PrefabOverrideBodyEntry) {
            return respawn(ReasonBodyIssue);
        }
    }

    if (prepared.frameMismatches != 0) {
        return respawn(ReasonFrame);
    }

    // C3: 차이에서 S를 빼고 모두 계획한 뒤 쓴다.
    ObjectAccessScope scope(world.Access());
    InPlaceDiff diff(allocator, world, before, *next, prepared.current.placement.overrides, *record,
                     asset);
    auto planned = diff.Plan();
    if (!planned) {
        return Out::Failure(planned.Error());
    }

    if (!planned.Value()) {
        return Out::Success(PrefabInPlaceOutcome::Respawn);
    }

    const Guid instanceGuid = record->instanceGuid;
    prefab_editor_detail::PrefabRevertPlanner& planner = diff.Planner();
    usize applied = 0;
    if (auto written = planner.Apply(applied); !written) {
        Log::Warning(LogPrefabInPlace,
                     "Prefab {Prefab} instance {Instance} in-place update stopped at node {Node} "
                     "field {Field} ({Error}); units written before stay and the instance is "
                     "respawned instead",
                     asset.value, instanceGuid, planner.PlanNode(applied),
                     planner.PlanField(applied), ErrorCodeName(written.Error()));
        return Out::Success(PrefabInPlaceOutcome::Respawn);
    }

    // 쓰기가 끝났다 — 추적 항목 원형을 바꾼다(실패면 다시 spawn이 S로 맞춘다).
    if (auto rebound = prefabs.RebindInstanceArchetype(prepared.id, next); !rebound) {
        Log::Warning(LogPrefabInPlace,
                     "Prefab {Prefab} instance {Instance} in-place update could not rebind the "
                     "archetype ({Error}); the instance is respawned instead",
                     asset.value, instanceGuid, ErrorCodeName(rebound.Error()));
        return Out::Success(PrefabInPlaceOutcome::Respawn);
    }

    return Out::Success(PrefabInPlaceOutcome::Updated);
}

} // namespace rocks
