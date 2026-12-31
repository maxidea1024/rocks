#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabOverrideMerge.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// 층 집합 병합 시험이다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.5·16.29.7·16.29.9절 PF7c1).
// 장면은 데이터만으로 만든다: Q = 원형, O = Q 인스턴스 J를 고쳐 모은 집합, A = source에서 같은
// 고침을 한 뒤 만든 원형(O 추가 노드는 같은 NodeGuid의 원형 노드), S_L = A 인스턴스 I를 더 고쳐
// 모은 집합이다. 등식 시험은 spawn(Q, R)을 모은 집합과 spawn(Q, O) 위에 I와 같은 고침을 한 뒤 모은
// 집합이 같은지 본다.
namespace rocks::prefab_override_test::merge_file {

using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;

namespace {

// 시험 값이다.
constexpr int32 BaseValue = 3;
constexpr int32 AppliedValue = 9;
constexpr int32 BaseTotal = 2;
constexpr int32 AppliedTotal = 6;
constexpr uint32 ScoreKey = 4;
constexpr int32 BaseScore = 5;
constexpr int32 AppliedScore = 8;
// 원형 Actor NodeGuid다(GuidLess 순).
constexpr Guid LowNode{0x4d52474eull, 1};
constexpr Guid HighNode{0x4d52474eull, 2};
constexpr Guid RootNode{0x4d52474eull, 3};
constexpr Guid ExtraNode{0x4d52474eull, 4};
// 추가 노드 NodeGuid다.
constexpr Guid BaseComponent{0x4d524743ull, 1};
constexpr Guid AppliedComponent{0x4d524743ull, 2};
constexpr Guid RootComponent{0x4d524743ull, 3};
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);

using Kind = PrefabOverrideEntryKind;

ObjectHandle AuthorAt(CollectScene& scene, Guid node) noexcept {
    SpawnParams params;
    params.level = scene.sourceLevel;
    params.entityGuid = node;
    auto actor = scene.source->SpawnActor<PrefabOverrideActor>(params);
    CHECK(actor);
    return actor ? actor.Value() : ObjectHandle{};
}

template <typename Edit>
bool EditActor(World& world, ObjectHandle actor, Edit edit) noexcept {
    return static_cast<bool>(world.With<PrefabOverrideActor>(
        actor, [&](PrefabOverrideActor& value) noexcept { return edit(value); }));
}

bool SetValue(World& world, ObjectHandle actor, int32 value) noexcept {
    return EditActor(world, actor, [value](PrefabOverrideActor& node) noexcept {
        node.value = value;
        return true;
    });
}

bool SetScore(World& world, ObjectHandle actor, int32 score) noexcept {
    bool inserted = false;
    const bool edited = EditActor(world, actor, [&](PrefabOverrideActor& node) noexcept {
        inserted = static_cast<bool>(node.scores.InsertOrAssign(ScoreKey, score));
        return true;
    });
    return edited && inserted;
}

// world의 actor에 total인 PrefabEventComponent를 더한다.
ObjectHandle AddEvent(World& world, ObjectHandle actor, int32 total) noexcept {
    auto component = world.AddComponent<PrefabEventComponent>(actor);
    CHECK(component);
    if (!component) {
        return ObjectHandle{};
    }

    CHECK(world.With<PrefabEventComponent>(
        component.Value(), [total](PrefabEventComponent& value) noexcept { value.total = total; }));
    return component.Value();
}

ObjectHandle AddedHandle(Span<const PrefabSpawnedNode> added, Guid node) noexcept {
    for (const PrefabSpawnedNode& entry : added) {
        if (entry.node == node) {
            return entry.handle;
        }
    }

    return ObjectHandle{};
}

// 고친 인스턴스다: spawn 노드, spawn 추가 노드, 고침이 더한 노드의 NodeGuid와 최상위 Actor.
struct Edited {
    explicit Edited(Allocator& allocator) noexcept
        : nodes(allocator), added(allocator), roots(allocator) {
    }

    Array<ObjectHandle> nodes;
    Array<PrefabSpawnedNode> added;
    AddedGuids guids;
    Array<ObjectHandle> roots;
};

// archetype을 set으로 spawn하고 edit으로 고친 뒤 archetype에 대고 모은다.
template <typename Edit>
Result<void> CollectEdited(CollectScene& scene, const SharedPtr<const PrefabArchetype>& archetype,
                           const PrefabOverrideSet* set, Edit edit,
                           PrefabOverrideSet& out) noexcept {
    Edited edited(scene.allocator);
    auto spawned = scene.Spawn(archetype, edited.nodes, set, {}, &edited.added);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    if (!edit(edited)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = edited.nodes.View();
    input.added = edited.added.View();
    input.addedRoots = edited.roots.View();
    input.guids = edited.guids.Guids();
    input.spawned = set;
    return CollectPrefabOverrides(*scene.prefabs, *archetype, input, out, &scene.issues);
}

bool NoEdit(Edited&) noexcept {
    return true;
}

bool SameAddress(const PrefabNodeAddress& left, const PrefabNodeAddress& right) noexcept {
    if (!(left.node == right.node) || left.instancePath.Size() != right.instancePath.Size()) {
        return false;
    }

    for (usize index = 0; index < left.instancePath.Size(); ++index) {
        if (!(left.instancePath[index] == right.instancePath[index])) {
            return false;
        }
    }

    return true;
}

bool SamePath(const Array<Guid>& left, const Array<Guid>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 두 집합이 항목마다 같다(같은 원형에 대고 모은 집합 — 번호 체계가 같다).
void CheckSameSet(const PrefabOverrideSet& left, const PrefabOverrideSet& right) noexcept {
    CHECK(left.archetypeNodes == right.archetypeNodes);
    REQUIRE(left.addresses.Size() == right.addresses.Size());
    for (usize index = 0; index < left.addresses.Size(); ++index) {
        CHECK(SameAddress(left.addresses[index], right.addresses[index]));
    }

    REQUIRE(left.values.Size() == right.values.Size());
    for (usize index = 0; index < left.values.Size(); ++index) {
        CHECK(left.values[index].address == right.values[index].address);
        CHECK(SamePath(left.values[index].path, right.values[index].path));
        CHECK(left.values[index].wireType == right.values[index].wireType);
        CHECK(SameByteArrays(left.values[index].payload, right.values[index].payload));
    }

    REQUIRE(left.keys.Size() == right.keys.Size());
    for (usize index = 0; index < left.keys.Size(); ++index) {
        CHECK(left.keys[index].address == right.keys[index].address);
        CHECK(SamePath(left.keys[index].path, right.keys[index].path));
        CHECK(left.keys[index].removed == right.keys[index].removed);
        CHECK(SameByteArrays(left.keys[index].key, right.keys[index].key));
        CHECK(SameByteArrays(left.keys[index].value, right.keys[index].value));
    }

    REQUIRE(left.added.Size() == right.added.Size());
    for (usize index = 0; index < left.added.Size(); ++index) {
        CHECK(left.added[index].kind == right.added[index].kind);
        CHECK(left.added[index].parent == right.added[index].parent);
        CHECK(left.added[index].type == right.added[index].type);
        CHECK(SameByteArrays(left.added[index].record, right.added[index].record));
    }

    REQUIRE(left.removed.Size() == right.removed.Size());
    for (usize index = 0; index < left.removed.Size(); ++index) {
        CHECK(left.removed[index] == right.removed[index]);
    }
}

// spawn(Q, R)을 모은 집합 = spawn(Q, O) 위에 edit을 한 뒤 모은 집합(16.28.5절 등식).
template <typename Edit>
void CheckSameAsLayered(CollectScene& scene, const SharedPtr<const PrefabArchetype>& q,
                        const PrefabOverrideSet& o, const PrefabOverrideSet& r,
                        Edit edit) noexcept {
    PrefabOverrideSet merged(scene.allocator);
    PrefabOverrideSet layered(scene.allocator);
    REQUIRE(CollectEdited(scene, q, &r, NoEdit, merged));
    REQUIRE(CollectEdited(scene, q, &o, edit, layered));
    CheckSameSet(merged, layered);
}

bool HasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code,
              Kind kind) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code && issue.kind == kind) {
            return true;
        }
    }

    return false;
}

uint32 AddressIn(const PrefabOverrideSet& set, Guid node) noexcept {
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        if (set.addresses[index].instancePath.IsEmpty() && set.addresses[index].node == node) {
            return static_cast<uint32>(index + 1);
        }
    }

    return 0;
}

Span<const Guid> FieldPath(const Guid& field) noexcept {
    return Span<const Guid>(&field, 1);
}

// 두 Actor 원형 Q(a·x)와 J를 고친 O, source에서 같은 고침을 한 A다.
struct Layered {
    explicit Layered(CollectScene& scene) noexcept : o(scene.allocator) {
    }

    ObjectHandle a;
    ObjectHandle x;
    SharedPtr<const PrefabArchetype> q;
    SharedPtr<const PrefabArchetype> applied;
    PrefabOverrideSet o;
};

// Q(a·x)를 만들고 O = J에서 a.value = BaseValue·a 아래 Component(BaseComponent, total
// BaseTotal)·a.scores[ScoreKey] = BaseScore를 모은 뒤, source를 같게 고쳐 A를 만든다.
bool MakeLayered(CollectScene& scene, Layered& layered, bool withComponent = true,
                 bool withScore = false) noexcept {
    layered.a = AuthorAt(scene, LowNode);
    layered.x = AuthorAt(scene, HighNode);
    const ObjectHandle roots[] = {layered.a, layered.x};
    layered.q = scene.Make(roots);
    if (!layered.q) {
        return false;
    }

    const SharedPtr<const PrefabArchetype>& q = layered.q;
    auto edit = [&](Edited& edited) noexcept {
        const ObjectHandle a = edited.nodes[CollectScene::AddressOf(*q, LowNode) - 1];
        if (!SetValue(*scene.target, a, BaseValue)) {
            return false;
        }

        if (withScore && !SetScore(*scene.target, a, BaseScore)) {
            return false;
        }

        if (withComponent) {
            edited.guids.Add(AddEvent(*scene.target, a, BaseTotal), BaseComponent);
        }

        return true;
    };
    if (!CollectEdited(scene, q, nullptr, edit, layered.o)) {
        return false;
    }

    // A: source를 같게 고친다(O 추가 노드는 같은 NodeGuid의 원형 노드).
    if (!SetValue(*scene.source, layered.a, BaseValue) ||
        (withScore && !SetScore(*scene.source, layered.a, BaseScore))) {
        return false;
    }

    AddedGuids guids;
    if (withComponent) {
        guids.Add(AddEvent(*scene.source, layered.a, BaseTotal), BaseComponent);
    }

    layered.applied = scene.Make(roots, guids.Guids());
    return static_cast<bool>(layered.applied);
}

// I(A 인스턴스)를 edit으로 고쳐 A에 대고 모은 S_L이다.
template <typename Edit>
bool CollectApplied(CollectScene& scene, const Layered& layered, Edit edit,
                    PrefabOverrideSet& out) noexcept {
    return static_cast<bool>(CollectEdited(scene, layered.applied, nullptr, edit, out));
}

} // namespace

// S_L 값이 같은 단위의 O 값을 덮는다: R에는 a.value가 하나이고 S_L payload다. 등식도 맞다.
TEST(PrefabMerge_ValueReplaces) {
    CollectScene scene(730);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    const SharedPtr<const PrefabArchetype>& applied = layered.applied;
    auto edit = [&](const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        return [&scene, archetype](Edited& edited) noexcept {
            return SetValue(*scene.target,
                            edited.nodes[CollectScene::AddressOf(*archetype, LowNode) - 1],
                            AppliedValue);
        };
    };
    PrefabOverrideSet selected(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, edit(applied), selected));
    REQUIRE(selected.values.Size() == 1);

    PrefabOverrideSet merged(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, &issues));
    CHECK(issues.IsEmpty());
    REQUIRE(merged.values.Size() == 1);
    CHECK(merged.values[0].address == AddressIn(merged, LowNode));
    CHECK(SameByteArrays(merged.values[0].payload, selected.values[0].payload));
    CheckSameAsLayered(scene, layered.q, layered.o, merged, edit(layered.q));
}

// S_L key가 같은 (경로, keyKind, key)의 O key를 덮는다.
TEST(PrefabMerge_KeyReplaces) {
    CollectScene scene(731);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false, true));
    REQUIRE(layered.o.keys.Size() == 1);
    auto edit = [&](const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        return [&scene, archetype](Edited& edited) noexcept {
            return SetScore(*scene.target,
                            edited.nodes[CollectScene::AddressOf(*archetype, LowNode) - 1],
                            AppliedScore);
        };
    };
    PrefabOverrideSet selected(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, edit(layered.applied), selected));
    REQUIRE(selected.keys.Size() == 1);

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, nullptr));
    REQUIRE(merged.keys.Size() == 1);
    CHECK(SameByteArrays(merged.keys[0].value, selected.keys[0].value));
    CheckSameAsLayered(scene, layered.q, layered.o, merged, edit(layered.q));
}

// S_L이 원형 노드 a를 지우면 R removed에 더하고 a를 주소로 둔 O 항목과 a 아래 O 추가 노드를
// 버린다.
TEST(PrefabMerge_RemoveArchetypeNodeDropsEntries) {
    CollectScene scene(732);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered));
    REQUIRE(layered.o.values.Size() == 1);
    REQUIRE(layered.o.added.Size() == 1);
    auto edit = [&](const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        return [&scene, archetype](Edited& edited) noexcept {
            return static_cast<bool>(scene.target->DestroyActor(
                edited.nodes[CollectScene::AddressOf(*archetype, LowNode) - 1]));
        };
    };
    PrefabOverrideSet selected(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, edit(layered.applied), selected));
    REQUIRE(selected.removed.Size() >= 1);

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, nullptr));
    CHECK(merged.values.IsEmpty());
    CHECK(merged.added.IsEmpty());
    REQUIRE(merged.removed.Size() == 1);
    CHECK(merged.removed[0] == AddressIn(merged, LowNode));
    CheckSameAsLayered(scene, layered.q, layered.o, merged, edit(layered.q));
}

// S_L이 O 추가 최상위 Actor y를 지우면 y와 그 아래 추가 Component를 버린다(R removed는 그대로).
TEST(PrefabMerge_RemoveAddedNodeDropsSubtree) {
    CollectScene scene(733);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle only[] = {a};
    auto q = scene.Make(only);
    REQUIRE(q);
    PrefabOverrideSet o(scene.allocator);
    auto addRoot = [&](Edited& edited) noexcept {
        const ObjectHandle y = scene.Outside<PrefabOverrideActor>();
        if (y.IsNull() || !edited.roots.TryPushBack(y)) {
            return false;
        }

        edited.guids.Add(y, RootNode);
        edited.guids.Add(AddEvent(*scene.target, y, BaseTotal), RootComponent);
        return true;
    };
    REQUIRE(CollectEdited(scene, q, nullptr, addRoot, o));
    REQUIRE(o.added.Size() == 2);

    // A: y는 원형 루트, 그 Component는 원형 노드다.
    const ObjectHandle y = AuthorAt(scene, RootNode);
    AddedGuids guids;
    guids.Add(AddEvent(*scene.source, y, BaseTotal), RootComponent);
    const ObjectHandle both[] = {a, y};
    auto applied = scene.Make(both, guids.Guids());
    REQUIRE(applied);
    PrefabOverrideSet selected(scene.allocator);
    auto removeRoot = [&](Edited& edited) noexcept {
        return static_cast<bool>(scene.target->DestroyActor(
            edited.nodes[CollectScene::AddressOf(*applied, RootNode) - 1]));
    };
    REQUIRE(CollectEdited(scene, applied, nullptr, removeRoot, selected));

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(
        MergePrefabOverrideSets(scene.allocator, scene.types, *q, o, selected, merged, nullptr));
    CHECK(merged.added.IsEmpty());
    CHECK(merged.removed.IsEmpty());
    auto removeAdded = [&](Edited& edited) noexcept {
        return static_cast<bool>(
            scene.target->DestroyActor(AddedHandle(edited.added.View(), RootNode)));
    };
    CheckSameAsLayered(scene, q, o, merged, removeAdded);
}

// S_L만 쓰는 layer 노드 x가 R 원형 칸 끝에 들어가 O 추가 노드 번호가 밀린다: O Component 부모는
// 그대로 a, S_L 추가 Component 부모는 x이고 x.partner(→ a) 참조 번호는 R 번호다. 등식도 맞다.
TEST(PrefabMerge_AddedRenumbers) {
    CollectScene scene(734);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered));
    auto edit = [&](const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        return [&scene, archetype](Edited& edited) noexcept {
            const ObjectHandle a = edited.nodes[CollectScene::AddressOf(*archetype, LowNode) - 1];
            const ObjectHandle x = edited.nodes[CollectScene::AddressOf(*archetype, HighNode) - 1];
            if (!SetValue(*scene.target, x, AppliedValue)) {
                return false;
            }

            auto linked = scene.target->With<PrefabOverrideActor>(
                x, [&](PrefabOverrideActor& value) noexcept {
                    return scene.target->Objects().SetReference(scene.target->Access(), x,
                                                                value.partner, a);
                });
            if (!linked) {
                return false;
            }

            edited.guids.Add(AddEvent(*scene.target, x, AppliedTotal), AppliedComponent);
            return true;
        };
    };
    PrefabOverrideSet selected(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, edit(layered.applied), selected));
    REQUIRE(selected.added.Size() == 1);

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, nullptr));
    const uint32 aAddress = AddressIn(merged, LowNode);
    const uint32 xAddress = AddressIn(merged, HighNode);
    REQUIRE(aAddress != 0);
    REQUIRE(xAddress != 0);
    CHECK(xAddress <= merged.archetypeNodes);
    CHECK(aAddress < xAddress);
    REQUIRE(merged.added.Size() == 2);
    CHECK(merged.addresses[merged.archetypeNodes].node == BaseComponent);
    CHECK(merged.added[0].parent == aAddress);
    CHECK(merged.addresses[merged.archetypeNodes + 1].node == AppliedComponent);
    CHECK(merged.added[1].parent == xAddress);
    CheckSameAsLayered(scene, layered.q, layered.o, merged, edit(layered.q));
}

// 같은 타입의 버전이 O와 S_L에서 다르면(옛 버전 O) 실패하고 out은 빈다.
TEST(PrefabMerge_StaleVersionConflictFails) {
    CollectScene scene(735);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    for (PrefabTypeVersion& row : layered.o.typeVersions) {
        if (row.type == GeneratedType<PrefabOverrideActor>::Id()) {
            ++row.version;
        }
    }

    PrefabOverrideSet selected(scene.allocator);
    auto edit = [&](Edited& edited) noexcept {
        return SetValue(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, HighNode) - 1],
                        AppliedValue);
    };
    REQUIRE(CollectApplied(scene, layered, edit, selected));

    PrefabOverrideSet merged(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o,
                                        selected, merged, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value));
    CHECK(merged.values.IsEmpty());
    CHECK(merged.addresses.IsEmpty());
}

// 같은 필드에서 O 통째 값과 S_L key가 섞이면(옛 버전 O) 실패한다 — 접지 않는다.
TEST(PrefabMerge_MixedKindsFail) {
    CollectScene scene(736);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    // O에 scores 통째 값을 둔다(옛 버전 수집이 낸 모양 — 병합은 payload를 읽지 않는다).
    const uint32 a = AddressIn(layered.o, LowNode);
    REQUIRE(a != 0);
    PrefabValueOverride whole(scene.allocator);
    whole.address = a;
    whole.wireType = U32Wire;
    const Guid scores = FieldOf<PrefabOverrideActor>("scores");
    REQUIRE(whole.path.TryAppend(FieldPath(scores)));
    REQUIRE(whole.payload.TryResize(sizeof(uint32)));
    for (uint8& byte : whole.payload) {
        byte = 0;
    }

    REQUIRE(layered.o.values.TryPushBack(Move(whole)));
    layered.o.values.Sort(
        [](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
            return left.address != right.address ? left.address < right.address
                                                 : GuidLess(left.path[0], right.path[0]);
        });

    PrefabOverrideSet selected(scene.allocator);
    auto edit = [&](Edited& edited) noexcept {
        return SetScore(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1],
                        AppliedScore);
    };
    REQUIRE(CollectApplied(scene, layered, edit, selected));
    REQUIRE(selected.keys.Size() == 1);

    PrefabOverrideSet merged(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o,
                                        selected, merged, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Key));
}

// S_L 통째 값(Atomic atom)은 그 진접두 아래 O key와 접두 겹침 O 값을 버린다.
TEST(PrefabMerge_WholeValueDropsKeys) {
    CollectScene scene(737);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    const uint32 a = AddressIn(layered.o, LowNode);
    REQUIRE(a != 0);
    // O에 atom 아래 key를 둔다(데이터 모양만 — 병합은 스키마를 보지 않고 경로로 판정한다).
    const Guid atom = FieldOf<PrefabOverrideActor>("atom");
    PrefabKeyOverride below(scene.allocator);
    below.address = a;
    below.keyKind = static_cast<uint32>(ValueKind::UInt32);
    REQUIRE(below.path.TryAppend(FieldPath(atom)));
    REQUIRE(below.path.TryPushBack(FieldOf<PrefabOverrideActor>("scores")));
    Array<uint8> key = U32Key(scene.allocator, ScoreKey);
    REQUIRE(below.key.TryAppend(key.View()));
    below.removed = true;
    REQUIRE(layered.o.keys.TryPushBack(Move(below)));

    PrefabOverrideSet selected(scene.allocator);
    auto edit = [&](Edited& edited) noexcept {
        return EditActor(*scene.target,
                         edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1],
                         [](PrefabOverrideActor& value) noexcept {
                             value.atom.a = AppliedValue;
                             return true;
                         });
    };
    REQUIRE(CollectApplied(scene, layered, edit, selected));
    REQUIRE(selected.values.Size() == 1);

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, nullptr));
    CHECK(merged.keys.IsEmpty());
    // a.value(O)와 atom(S_L) 둘이다.
    CHECK(merged.values.Size() == 2);
}

// 여러 고침(O 값·O 추가 Component, S_L 값·key·참조·추가·layer 노드)을 섞어도 등식이 맞다.
TEST(PrefabMerge_SameAsLayeredSpawn) {
    CollectScene scene(738);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, true, true));
    auto edit = [&](const SharedPtr<const PrefabArchetype>& archetype) noexcept {
        return [&scene, archetype](Edited& edited) noexcept {
            const ObjectHandle a = edited.nodes[CollectScene::AddressOf(*archetype, LowNode) - 1];
            const ObjectHandle x = edited.nodes[CollectScene::AddressOf(*archetype, HighNode) - 1];
            if (!SetValue(*scene.target, a, AppliedValue) ||
                !SetScore(*scene.target, a, AppliedScore) ||
                !EditActor(*scene.target, x, [](PrefabOverrideActor& value) noexcept {
                    value.limit = AppliedValue;
                    return true;
                })) {
                return false;
            }

            auto linked = scene.target->With<PrefabOverrideActor>(
                a, [&](PrefabOverrideActor& value) noexcept {
                    return scene.target->Objects().SetReference(scene.target->Access(), a,
                                                                value.partner, x);
                });
            if (!linked) {
                return false;
            }

            edited.guids.Add(AddEvent(*scene.target, x, AppliedTotal), AppliedComponent);
            return true;
        };
    };
    PrefabOverrideSet selected(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, edit(layered.applied), selected));

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, nullptr));
    CheckSameAsLayered(scene, layered.q, layered.o, merged, edit(layered.q));
}

// S_L 원형 칸이 O에도 layer에도 없는 주소면 계약 위반이다.
TEST(PrefabMerge_UnknownAddressFails) {
    CollectScene scene(739);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    PrefabOverrideSet selected(scene.allocator);
    auto edit = [&](Edited& edited) noexcept {
        return SetValue(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, HighNode) - 1],
                        AppliedValue);
    };
    REQUIRE(CollectApplied(scene, layered, edit, selected));
    const uint32 x = AddressIn(selected, HighNode);
    REQUIRE(x != 0);
    selected.addresses[x - 1].node = RootNode;

    PrefabOverrideSet merged(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o,
                                        selected, merged, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverridePathInvalid, Kind::Value));
    CHECK(!MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, layered.o,
                                   layered.o, nullptr));
}

// S_L이 O 추가 Component(A에서는 원형 노드)의 값을 고치면 R에서 그 추가 주소의 값 항목이 되고
// 등식이 맞다(spawn은 추가 Record 뒤에 값을 적용한다).
TEST(PrefabMerge_AddedNodeValueEdited) {
    CollectScene scene(740);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered));
    auto setTotal = [&scene](ObjectHandle component) noexcept {
        return static_cast<bool>(scene.target->With<PrefabEventComponent>(
            component, [](PrefabEventComponent& value) noexcept { value.total = AppliedTotal; }));
    };
    PrefabOverrideSet selected(scene.allocator);
    auto editApplied = [&](Edited& edited) noexcept {
        return setTotal(edited.nodes[CollectScene::AddressOf(*layered.applied, BaseComponent) - 1]);
    };
    REQUIRE(CollectApplied(scene, layered, editApplied, selected));
    REQUIRE(selected.values.Size() == 1);

    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o, selected,
                                    merged, nullptr));
    REQUIRE(merged.values.Size() == 2);
    const uint32 component = AddressIn(merged, BaseComponent);
    CHECK(component > merged.archetypeNodes);
    CHECK(merged.values[1].address == component);
    auto editLayered = [&](Edited& edited) noexcept {
        return setTotal(AddedHandle(edited.added.View(), BaseComponent));
    };
    CheckSameAsLayered(scene, layered.q, layered.o, merged, editLayered);
}

// O 원형 칸이 layer에 없으면(고아 — 타입 없음) 번호 표가 항등이 아닐 때 wire로 본다: 바뀔 번호가
// 없으면 byte 그대로 남고, O 추가 노드 번호를 담으면 NeedsReview로 실패한다. O는 옛 원형(a·x·z)에
// 대고 모았고 layer(a·x·n)는 z를 잃고 n을 얻었다 — S_L이 n을 고치면 n이 R 원형 칸 끝에 들어가 O
// 추가 노드 번호가 밀린다.
TEST(PrefabMerge_OrphanSlotCheckedByWire) {
    CollectScene scene(741);
    REQUIRE(scene.ready);
    constexpr int32 LargeValue = 100000;
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle x = AuthorAt(scene, HighNode);
    const ObjectHandle z = AuthorAt(scene, RootNode);
    const ObjectHandle n = AuthorAt(scene, ExtraNode);
    const ObjectHandle withZ[] = {a, x, z};
    const ObjectHandle withoutZ[] = {a, x, n};
    auto old = scene.Make(withZ);
    auto layer = scene.Make(withoutZ);
    REQUIRE(old);
    REQUIRE(layer);
    auto nEdit = [&](Edited& edited) noexcept {
        return SetValue(*scene.target, edited.nodes[CollectScene::AddressOf(*layer, ExtraNode) - 1],
                        AppliedValue);
    };
    PrefabOverrideSet selected(scene.allocator);
    REQUIRE(CollectEdited(scene, layer, nullptr, nEdit, selected));

    // 바뀔 번호 없음: z.value(주소 수보다 큰 정수)만.
    PrefabOverrideSet plain(scene.allocator);
    auto zValue = [&](Edited& edited) noexcept {
        return SetValue(*scene.target, edited.nodes[CollectScene::AddressOf(*old, RootNode) - 1],
                        LargeValue);
    };
    REQUIRE(CollectEdited(scene, old, nullptr, zValue, plain));
    PrefabOverrideSet merged(scene.allocator);
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *layer, plain, selected, merged,
                                    nullptr));
    const uint32 zSlot = AddressIn(plain, RootNode);
    REQUIRE(zSlot != 0);
    bool kept = false;
    for (const PrefabValueOverride& value : merged.values) {
        if (value.address == zSlot) {
            kept = SameByteArrays(value.payload, plain.values[0].payload);
        }
    }

    CHECK(kept);

    // 바뀔 번호 있음: z.partner가 O 추가 Actor y를 가리킨다(n이 layer 칸으로 들어가 y 번호가
    // 밀린다).
    PrefabOverrideSet linked(scene.allocator);
    auto zPartner = [&](Edited& edited) noexcept {
        const ObjectHandle y = scene.Outside<PrefabOverrideActor>();
        if (y.IsNull() || !edited.roots.TryPushBack(y)) {
            return false;
        }

        edited.guids.Add(y, RootComponent);
        const ObjectHandle zNode = edited.nodes[CollectScene::AddressOf(*old, RootNode) - 1];
        auto set = scene.target->With<PrefabOverrideActor>(
            zNode, [&](PrefabOverrideActor& value) noexcept {
                return scene.target->Objects().SetReference(scene.target->Access(), zNode,
                                                            value.partner, y);
            });
        return static_cast<bool>(set);
    };
    REQUIRE(CollectEdited(scene, old, nullptr, zPartner, linked));
    REQUIRE(linked.added.Size() == 1);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = MergePrefabOverrideSets(scene.allocator, scene.types, *layer, linked, selected,
                                        merged, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value));
}

// O key 경로와 S_L 값 경로가 같으면(같은 필드에 key와 통째 값 — 옛 버전 S_L 모양) 실패한다.
TEST(PrefabMerge_MixedKindsValueSideFails) {
    CollectScene scene(742);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false, true));
    REQUIRE(layered.o.keys.Size() == 1);
    PrefabOverrideSet selected(scene.allocator);
    auto edit = [&](Edited& edited) noexcept {
        return SetValue(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1],
                        AppliedValue);
    };
    REQUIRE(CollectApplied(scene, layered, edit, selected));
    REQUIRE(selected.values.Size() == 1);
    // S_L 값을 scores 통째 값 모양으로 바꾼다(병합은 덮기 판정에서 payload를 읽지 않는다).
    selected.values[0].path[0] = FieldOf<PrefabOverrideActor>("scores");

    PrefabOverrideSet merged(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = MergePrefabOverrideSets(scene.allocator, scene.types, *layered.q, layered.o,
                                        selected, merged, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value));
}

// 빼기(16.29.13절): D 값·key가 덮는 O 값·key를 버리고 O 추가 노드는 남긴다. O에 없는 노드의 D
// 항목은 뺄 것이 없다.
TEST(PrefabMerge_SubtractValuesAndKeys) {
    CollectScene scene(770);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, true, true));
    REQUIRE(layered.o.values.Size() == 1);
    REQUIRE(layered.o.keys.Size() == 1);
    REQUIRE(layered.o.added.Size() == 1);
    auto both = [&](Edited& edited) noexcept {
        const ObjectHandle a = edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1];
        return SetValue(*scene.target, a, AppliedValue) && SetScore(*scene.target, a, AppliedScore);
    };
    PrefabOverrideSet erase(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, both, erase));
    REQUIRE(erase.values.Size() == 1);
    REQUIRE(erase.keys.Size() == 1);

    PrefabOverrideSet out(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    REQUIRE(SubtractPrefabOverrideSet(scene.allocator, scene.types, *layered.q, layered.o, erase,
                                      out, &issues));
    CHECK(issues.IsEmpty());
    CHECK(out.values.IsEmpty());
    CHECK(out.keys.IsEmpty());
    REQUIRE(out.added.Size() == 1);
    CHECK(out.added[0].parent == AddressIn(out, LowNode));
    CHECK(out.removed.IsEmpty());

    // x만 고친 D는 O에 없는 노드라 O가 그대로다.
    auto onlyX = [&](Edited& edited) noexcept {
        return SetValue(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, HighNode) - 1],
                        AppliedValue);
    };
    PrefabOverrideSet other(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, onlyX, other));
    REQUIRE(other.values.Size() == 1);
    PrefabOverrideSet kept(scene.allocator);
    REQUIRE(SubtractPrefabOverrideSet(scene.allocator, scene.types, *layered.q, layered.o, other,
                                      kept, nullptr));
    REQUIRE(kept.values.Size() == 1);
    CHECK(kept.values[0].address == AddressIn(kept, LowNode));
    CHECK(SameByteArrays(kept.values[0].payload, layered.o.values[0].payload));
    REQUIRE(kept.keys.Size() == 1);
    CHECK(SameByteArrays(kept.keys[0].value, layered.o.keys[0].value));
    CHECK(kept.added.Size() == 1);
}

// D가 원형 노드 a를 지우면 a를 주소로 둔 O 값과 a 아래 O 추가 노드를 버리고 removed에는 더하지
// 않는다.
TEST(PrefabMerge_SubtractRemovedDropsSubtree) {
    CollectScene scene(771);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered));
    REQUIRE(layered.o.values.Size() == 1);
    REQUIRE(layered.o.added.Size() == 1);
    auto remove = [&](Edited& edited) noexcept {
        return static_cast<bool>(scene.target->DestroyActor(
            edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1]));
    };
    PrefabOverrideSet erase(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, remove, erase));
    REQUIRE(!erase.removed.IsEmpty());

    PrefabOverrideSet out(scene.allocator);
    REQUIRE(SubtractPrefabOverrideSet(scene.allocator, scene.types, *layered.q, layered.o, erase,
                                      out, nullptr));
    CHECK(out.values.IsEmpty());
    CHECK(out.added.IsEmpty());
    CHECK(out.removed.IsEmpty());
}

// O 값이 D 값의 진조상이거나 D key 필드를 통째 값으로 쥐면 NeedsReview로 실패하고 out은 빈
// 집합이다.
TEST(PrefabMerge_SubtractAncestorValueFails) {
    CollectScene scene(772);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    REQUIRE(layered.o.values.Size() == 1);
    auto value = [&](Edited& edited) noexcept {
        return SetValue(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1],
                        AppliedValue);
    };
    PrefabOverrideSet erase(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, value, erase));
    REQUIRE(erase.values.Size() == 1);
    // D 값을 O 값 단위 아래 칸 모양으로 바꾼다(빼기는 payload·타입 경로를 읽지 않는다).
    constexpr Guid InnerField{0x4d525355ull, 1};
    REQUIRE(erase.values[0].path.TryPushBack(InnerField));

    PrefabOverrideSet out(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = SubtractPrefabOverrideSet(scene.allocator, scene.types, *layered.q, layered.o,
                                          erase, out, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value));
    CHECK(IsEmptyPrefabOverrideSet(out));

    // D key 경로가 O 통째 값 경로와 같다.
    auto score = [&](Edited& edited) noexcept {
        return SetScore(*scene.target,
                        edited.nodes[CollectScene::AddressOf(*layered.applied, LowNode) - 1],
                        AppliedScore);
    };
    PrefabOverrideSet keyed(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, score, keyed));
    REQUIRE(keyed.keys.Size() == 1);
    keyed.keys[0].path[0] = FieldOf<PrefabOverrideActor>("value");
    issues.Clear();
    auto mixed = SubtractPrefabOverrideSet(scene.allocator, scene.types, *layered.q, layered.o,
                                           keyed, out, &issues);
    REQUIRE(!mixed);
    CHECK(mixed.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Key));
}

// D에 추가 노드가 있으면 InvalidArgument와 PathInvalid다(빼기 집합은 원형 칸만 가진다).
TEST(PrefabMerge_SubtractRejectsAdded) {
    CollectScene scene(773);
    REQUIRE(scene.ready);
    Layered layered(scene);
    REQUIRE(MakeLayered(scene, layered, false));
    auto add = [&](Edited& edited) noexcept {
        const ObjectHandle x =
            edited.nodes[CollectScene::AddressOf(*layered.applied, HighNode) - 1];
        edited.guids.Add(AddEvent(*scene.target, x, AppliedTotal), AppliedComponent);
        return true;
    };
    PrefabOverrideSet erase(scene.allocator);
    REQUIRE(CollectApplied(scene, layered, add, erase));
    REQUIRE(erase.added.Size() == 1);

    PrefabOverrideSet out(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto made = SubtractPrefabOverrideSet(scene.allocator, scene.types, *layered.q, layered.o,
                                          erase, out, &issues);
    REQUIRE(!made);
    CHECK(made.Error() == ErrorCode::InvalidArgument);
    CHECK(HasIssue(issues.View(), AssetDiagnosticCode::PrefabOverridePathInvalid, Kind::Value));
    CHECK(IsEmptyPrefabOverrideSet(out));
}

} // namespace rocks::prefab_override_test::merge_file
