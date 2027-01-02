#include <EditorBackend/WorldEditing/SimulationChanges.h>
#include "../Commands/CommandValidation.h"
#include "../Transactions/TransactionCapture.h"

#include <cstring>

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <ObjectSerialization/PartialRecord.h>
#include <ObjectSerialization/StructRecord.h>
#include <Serialization/Record.h>
#include <World/Actor.generated.h>
#include <World/EntityRef.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

namespace rocks::editor {

namespace {

// 편집 World에 짝이 없는 대상의 참조 번호다. 짝이 있는 번호는 이보다 작다.
constexpr uint32 LostSimulationReference = 0x80000000u;
// 월드 자리를 비교하는 오차다(위치 cm, 회전과 크기는 성분). 변환을 거친 값의 반올림을 다름으로 보지
// 않는다.
constexpr double SimulationLocationTolerance = 1.0e-3;
constexpr double SimulationRotationTolerance = 1.0e-6;
constexpr double SimulationScaleTolerance = 1.0e-6;
// SceneComponent 상대 변환의 도구 이름이다.
constexpr StringView RelativeTransformFieldName = "relativeTransform";

// 객체 하나의 다른 값이다.
struct SimulationDifference {
    explicit SimulationDifference(Allocator& allocator) noexcept
        : fields(allocator), record(allocator) {
    }

    // 옮길 최상위 필드와, 그 필드만 담은 게임 쪽 Record다.
    Array<Guid> fields;
    Array<uint8> record;
    // 다르지만 짝이 없는 것을 가리켜 둔 필드 수다.
    uint32 skipped = 0;
    // 상대 변환 대신 월드 자리를 옮겨야 한다.
    bool movesInWorld = false;
};

// 월드 자리를 옮길 컴포넌트다.
struct SimulationPlacement {
    // 게임 World의 컴포넌트와, 그 Actor의 actors_ 색인이다.
    ObjectHandle object;
    usize actor = 0;
    // 편집 World에서 위에 붙은 부모의 수다.
    uint32 depth = 0;
};

// 고른 Actor가 속한 prefab 인스턴스다.
struct SimulationInstance {
    Guid key;
    // 처음 만난 Actor다(actors_의 색인 — 옮긴 수를 여기에 센다).
    usize actor = 0;
};

// 게임에서 인스턴스가 통째로 움직인 결과다.
enum class SimulationMove : uint8 {
    Same,
    Moved,
    // 루트들이 서로 다르게 움직여 배치 하나의 자리로 나타낼 수 없다.
    Uneven
};

// 값을 되쓰는 문맥이다(EditObjects 쓰기 함수).
struct SimulationWrite {
    Allocator& allocator;
    TransactionHistory& history;
    TransactionTarget& values;
    uint64 recordFailures = 0;
};

EditWrite WriteSimulationValues(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<SimulationWrite*>(user);
    // 앞선 값을 기록하지 못했으면 undo로 돌릴 수 없으므로 쓰지 않는다.
    if (write.history.RecordFailures() != write.recordFailures) {
        return EditWrite{.state = EditWriteState::NotWritten,
                         .changed = false,
                         .error = write.history.LastRecordError()};
    }

    ObjectRegistry& registry = write.history.Registry();
    const ObjectAccessContext& access = write.history.Access();
    if (auto written =
            detail::ExchangeFields(write.allocator, registry, access, object, write.values);
        !written) {
        return EditWrite{
            .state = EditWriteState::NotWritten, .changed = false, .error = written.Error()};
    }

    // 떠 둔 값 쓰기는 필드 통지를 내지 않는다.
    for (const TransactionField& field : write.values.fields) {
        (void)registry.NotifyIfTarget(access, object, field.field);
    }

    return EditWrite{.state = EditWriteState::Written, .changed = true, .error = ErrorCode::None};
}

Result<void> FindLostReference(const ReferenceSlotInfo& slot, void* user) noexcept {
    if (slot.number == LostSimulationReference) {
        *static_cast<bool*>(user) = true;
    }

    return Result<void>::Success();
}

bool SameSimulationBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 두 월드 자리가 오차 안에서 같은지다.
bool SamePlace(const Transform& from, const Transform& to) noexcept {
    // q와 -q는 같은 회전이다.
    const Quatd opposite(-to.rotation.x, -to.rotation.y, -to.rotation.z, -to.rotation.w);
    return (from.rotation.Equals(to.rotation, SimulationRotationTolerance) ||
            from.rotation.Equals(opposite, SimulationRotationTolerance)) &&
           from.translation.Equals(to.translation, SimulationLocationTolerance) &&
           from.scale.Equals(to.scale, SimulationScaleTolerance);
}

StringView FieldNameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = EffectiveToolName(field);
    return StringView(name.Data(), name.Size());
}

// 두 World의 같은 Actor를 비교하고 옮긴다. 부르는 동안만 산다.
class SimulationCopier {
public:
    SimulationCopier(Allocator& allocator, WorldDocument& document, World& game) noexcept
        : allocator_(allocator), document_(document), edit_(document.GetWorld()), game_(game),
          actors_(allocator), placed_(allocator), instances_(allocator), components_(allocator),
          placements_(allocator), numbers_(allocator), handles_(allocator) {
    }

    // objects의 Actor를 겹치지 않게 모은다.
    Result<void> CollectActors(Span<const ObjectHandle> objects) noexcept;
    // 옮길 것이 하나라도 있는지다.
    Result<bool> HasChanges() noexcept;
    // 모두 옮긴다(열린 기록 안).
    Result<void> Keep(SimulationChanges& changes) noexcept;

private:
    static Result<uint32> NumberEditReference(ObjectHandle target, bool weak, void* user) noexcept;
    static Result<uint32> NumberGameReference(ObjectHandle target, bool weak, void* user) noexcept;
    static Result<ObjectHandle> ResolveReference(uint32 wire, bool weak, void* user) noexcept;

    // 게임 World의 객체와 짝인 편집 World의 객체다. 없으면 null이다.
    ObjectHandle Counterpart(ObjectHandle object) noexcept;
    // actor의 컴포넌트를 components_에 모은다.
    Result<void> ListComponents(ObjectHandle actor) noexcept;
    // 편집 객체의 참조 번호다.
    Result<uint32> NumberOf(ObjectHandle object) noexcept;
    // 인스턴스에서 고칠 수 있고 옮길 수 있는 필드인지다.
    bool IsKeptField(const TypeSchema& schema, const FieldSchema& field, Span<const Guid> all,
                     ObjectHandle target) noexcept;
    // actor의 인스턴스를 instances_에 한 번 적는다. 추적하지 않는 것이면 거짓이다.
    Result<bool> NoteInstance(ObjectHandle target, usize actor) noexcept;
    // key 인스턴스의 최상위 루트들이 게임에서 있는 자리를 배치 하나의 자리 to로 바꾼다.
    Result<SimulationMove> FindMove(const Guid& key, Transform& to) noexcept;
    // 게임에서 움직인 인스턴스를 통째로 옮기고 properties(actors_의 색인)에 하나씩 센다.
    Result<void> MoveInstances(Span<uint32> properties, SimulationChanges& changes) noexcept;
    // 붙은 부모가 다르거나 어느 쪽에 앵커가 있어 상대 변환을 그대로 옮길 수 없는지다.
    bool MovesInWorld(ObjectHandle object, ObjectHandle target) noexcept;
    // object의 월드 자리가 되는 target의 상대 변환이다. 이미 그 자리면 거짓이다.
    Result<bool> PlaceInWorld(ObjectHandle object, ObjectHandle target,
                              Transform& relative) noexcept;
    // 둘의 다른 필드를 모은다. 월드 자리를 옮길 것은 표시만 한다. firstOnly면 처음 하나를 찾고
    // 끝낸다(로그 없음, 월드 자리도 필드 하나로 본다).
    Result<void> Compare(ObjectHandle object, ObjectHandle target, bool firstOnly,
                         SimulationDifference& out) noexcept;
    // 다른 필드를 target에 쓴다. 쓴 필드 수를 준다.
    Result<uint32> Write(ObjectHandle target, SimulationDifference& difference,
                         uint32& skipped) noexcept;
    // difference의 값을 가진 임시 객체에서 값을 떠 values에 담는다.
    Result<void> Capture(ObjectHandle target, const SimulationDifference& difference,
                         TransactionTarget& values, uint32& skipped) noexcept;
    // actors_[actor]의 객체 하나를 비교하고 옮긴다. 월드 자리를 옮길 것은 placements_에 더한다.
    // 할당 실패가 아닌 오류는 Warning 뒤 넘어간다.
    Result<uint32> CopyObject(ObjectHandle object, usize actor, uint32& skipped) noexcept;
    // placements_의 자리를 부모부터 옮기고 쓴 수를 properties(actors_의 색인)에 더한다.
    Result<void> CopyPlacements(Span<uint32> properties, uint32& skipped) noexcept;
    Result<uint32> CopyPlacement(ObjectHandle object, uint32& skipped) noexcept;
    // target의 상대 변환이 relative인 Record를 out에 담는다.
    Result<void> EncodePlacement(ObjectHandle target, const Transform& relative,
                                 SimulationDifference& out) noexcept;
    // 할당 실패만 오류로 두고, 그 밖은 Warning과 넘어간 수로 바꾼다.
    Result<uint32> PassFailure(ObjectHandle target, ErrorCode error, usize fields,
                               uint32& skipped) noexcept;

    Allocator& allocator_;
    WorldDocument& document_;
    World& edit_;
    World& game_;
    Array<ObjectHandle> actors_;
    // 모으지 않은 prefab 인스턴스의 Actor다.
    Array<ObjectHandle> placed_;
    Array<SimulationInstance> instances_;
    Array<ObjectHandle> components_;
    Array<SimulationPlacement> placements_;
    // 편집 객체의 참조 번호다(1부터 — handles_의 색인 + 1).
    HashMap<ObjectHandle, uint32> numbers_;
    Array<ObjectHandle> handles_;
};

Result<void> SimulationCopier::CollectActors(Span<const ObjectHandle> objects) noexcept {
    for (const ObjectHandle object : objects) {
        const ObjectHandle actor = game_.GetOwningActor(object);
        if (actor.IsNull() || game_.IsPendingDestroy(actor) ||
            actors_.Find(actor) != Array<ObjectHandle>::NotFound) {
            continue;
        }

        bool refused = false;
        if (const ObjectHandle target = Counterpart(actor); !target.IsNull() &&
                                                            document_.ArePlacedPrefabsLocked() &&
                                                            IsPlacedPrefabObject(edit_, target)) {
            auto noted = NoteInstance(target, actors_.Size());
            if (!noted) {
                return Result<void>::Failure(noted.Error());
            }

            refused = !noted.Value();
        }

        // 레벨에서 고칠 수 없는 것은 모으지 않는다. 같은 Actor를 두 번 세지 않게 따로 적는다.
        if (refused) {
            if (placed_.Find(actor) == Array<ObjectHandle>::NotFound) {
                if (auto pushed = placed_.TryPushBack(actor); !pushed) {
                    return pushed;
                }
            }

            continue;
        }

        if (auto pushed = actors_.TryPushBack(actor); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<bool> SimulationCopier::NoteInstance(ObjectHandle target, usize actor) noexcept {
    const PlacedPrefab placed = FindPlacedPrefab(edit_, target);
    if (placed.key == Guid{}) {
        return Result<bool>::Success(false);
    }

    for (const SimulationInstance& instance : instances_) {
        if (instance.key == placed.key) {
            return Result<bool>::Success(true);
        }
    }

    auto pushed = instances_.TryPushBack({.key = placed.key, .actor = actor});
    return pushed ? Result<bool>::Success(true) : Result<bool>::Failure(pushed.Error());
}

Result<SimulationMove> SimulationCopier::FindMove(const Guid& key, Transform& to) noexcept {
    using Out = Result<SimulationMove>;
    Array<ObjectHandle> roots(allocator_);
    if (auto listed = AppendPlacedActors(edit_, key, roots); !listed) {
        return Out::Failure(listed.Error());
    }

    const auto worldOf = [](World& world, ObjectHandle component) noexcept {
        return world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
            Transform at = scene.WorldTransformOrComponents();
            at.scale = scene.WorldScale3D();
            return at;
        });
    };
    bool found = false;
    bool moved = false;
    for (const ObjectHandle actor : roots) {
        // 게임이 없앤 Actor와 루트가 없는 Actor는 보지 않는다.
        auto ref = edit_.MakeEntityRef(allocator_, actor);
        const ObjectHandle other = ref ? game_.Resolve(ref.Value()) : ObjectHandle();
        if (other.IsNull() || game_.IsPendingDestroy(other)) {
            continue;
        }

        const auto rootOf = [](World& world, ObjectHandle owner) noexcept {
            auto root = world.With<Actor>(
                owner, [](Actor& value) noexcept { return value.RootComponent(); });
            return root ? root.Value() : ObjectHandle();
        };
        const ObjectHandle root = rootOf(edit_, actor);
        const ObjectHandle gameRoot = rootOf(game_, other);
        auto relative = edit_.With<SceneComponent>(root, [](SceneComponent& scene) noexcept {
            return scene.Parent().IsNull() ? Optional<Transform>(scene.RelativeTransform())
                                           : Optional<Transform>();
        });
        if (!relative || !relative.Value().HasValue() || gameRoot.IsNull()) {
            continue;
        }

        const auto current = worldOf(edit_, root);
        const auto wanted = worldOf(game_, gameRoot);
        if (!current || !wanted) {
            return Out::Failure(current ? wanted.Error() : current.Error());
        }

        moved = moved || !SamePlace(current.Value(), wanted.Value());
        const Transform& local = relative.Value().Value();
        if (!found) {
            // 루트 자리 = local * 배치 자리에서 배치 자리를 푼다.
            const Transform& at = wanted.Value();
            if (local.scale.x == 0.0 || local.scale.y == 0.0 || local.scale.z == 0.0) {
                return Out::Success(SamePlace(current.Value(), at) ? SimulationMove::Same
                                                                   : SimulationMove::Uneven);
            }

            to.rotation = at.rotation * local.rotation.Conjugate();
            to.scale = Vec3d(at.scale.x / local.scale.x, at.scale.y / local.scale.y,
                             at.scale.z / local.scale.z);
            to.translation = Vec3d(0.0, 0.0, 0.0);
            to.translation = at.translation - to.TransformPoint(local.translation);
            found = true;
        }

        // 모든 루트가 같은 배치 자리로 설명되어야 한다.
        Transform expected;
        expected.rotation = to.rotation * local.rotation;
        expected.scale = local.scale * to.scale;
        expected.translation = to.TransformPoint(local.translation);
        if (!SamePlace(expected, wanted.Value())) {
            return Out::Success(SimulationMove::Uneven);
        }
    }

    return Out::Success(moved ? SimulationMove::Moved : SimulationMove::Same);
}

Result<void> SimulationCopier::MoveInstances(Span<uint32> properties,
                                             SimulationChanges& changes) noexcept {
    if (instances_.IsEmpty()) {
        return Result<void>::Success();
    }

    edit_.FlushDeferredEditEffects();
    for (const SimulationInstance& instance : instances_) {
        Transform to;
        auto move = FindMove(instance.key, to);
        if (!move) {
            return Result<void>::Failure(move.Error());
        }

        if (move.Value() == SimulationMove::Uneven) {
            ++changes.unevenPrefabs;
            continue;
        }

        if (move.Value() == SimulationMove::Same) {
            continue;
        }

        auto moved = MovePlacedPrefabsRecorded(document_.History(), edit_,
                                               Span<const Guid>(&instance.key, 1),
                                               Span<const Transform>(&to, 1));
        if (moved) {
            ++properties[instance.actor];
            continue;
        }

        if (moved.Error() == ErrorCode::OutOfMemory) {
            return moved;
        }

        Log::Warning(LogEditorBackend,
                     "Keep Simulation Changes could not move a prefab instance ({Error})",
                     ErrorCodeName(moved.Error()));
        ++changes.skipped;
    }

    return Result<void>::Success();
}

Result<bool> SimulationCopier::HasChanges() noexcept {
    for (const SimulationInstance& instance : instances_) {
        // 서로 다르게 움직인 것도 있다고 답한다. 부르면 옮기지 못한 까닭을 알린다.
        Transform to;
        auto move = FindMove(instance.key, to);
        if (!move && move.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(move.Error());
        }

        if (move && move.Value() != SimulationMove::Same) {
            return Result<bool>::Success(true);
        }
    }

    const auto differs = [this](ObjectHandle object) noexcept {
        const ObjectHandle target = Counterpart(object);
        if (target.IsNull()) {
            return Result<bool>::Success(false);
        }

        SimulationDifference difference(allocator_);
        if (auto compared = Compare(object, target, true, difference); !compared) {
            // 볼 수 없는 객체는 없는 것으로 본다. 옮길 때 원인을 남긴다.
            return compared.Error() == ErrorCode::OutOfMemory
                       ? Result<bool>::Failure(compared.Error())
                       : Result<bool>::Success(false);
        }

        return Result<bool>::Success(!difference.fields.IsEmpty());
    };

    for (const ObjectHandle actor : actors_) {
        auto found = differs(actor);
        if (!found || found.Value()) {
            return found;
        }

        if (auto listed = ListComponents(actor); !listed) {
            return Result<bool>::Failure(listed.Error());
        }

        for (const ObjectHandle component : components_) {
            found = differs(component);
            if (!found || found.Value()) {
                return found;
            }
        }
    }

    return Result<bool>::Success(false);
}

Result<void> SimulationCopier::Keep(SimulationChanges& changes) noexcept {
    changes.placedPrefabs = static_cast<uint32>(placed_.Size());
    Array<uint32> properties(allocator_);
    if (auto resized = properties.TryResize(actors_.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < actors_.Size(); ++index) {
        const ObjectHandle actor = actors_[index];
        auto copied = CopyObject(actor, index, changes.skipped);
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        properties[index] = copied.Value();
        if (auto listed = ListComponents(actor); !listed) {
            return listed;
        }

        // 컴포넌트의 짝은 쓰기 바로 앞에 찾는다. Actor 값을 쓰면 컴포넌트가 다시 만들어질 수 있다.
        for (const ObjectHandle component : components_) {
            copied = CopyObject(component, index, changes.skipped);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            properties[index] += copied.Value();
        }
    }

    // 인스턴스에 붙은 것의 자리는 인스턴스를 옮긴 뒤에 맞춘다.
    if (auto moved = MoveInstances(properties.View(), changes); !moved) {
        return moved;
    }

    // 월드 자리는 부모의 값이 모두 정해진 뒤에 맞춘다. 고른 순서가 결과를 바꾸지 않는다.
    if (auto placed = CopyPlacements(properties.View(), changes.skipped); !placed) {
        return placed;
    }

    for (usize index = 0; index < actors_.Size(); ++index) {
        if (properties[index] == 0) {
            continue;
        }

        changes.properties += properties[index];
        if (changes.actors++ == 0) {
            changes.firstActor = Counterpart(actors_[index]);
        }
    }

    return Result<void>::Success();
}

Result<uint32> SimulationCopier::NumberEditReference(ObjectHandle target, bool,
                                                     void* user) noexcept {
    return static_cast<SimulationCopier*>(user)->NumberOf(target);
}

Result<uint32> SimulationCopier::NumberGameReference(ObjectHandle target, bool,
                                                     void* user) noexcept {
    auto& self = *static_cast<SimulationCopier*>(user);
    const ObjectHandle counterpart = self.Counterpart(target);
    return counterpart.IsNull() ? Result<uint32>::Success(LostSimulationReference)
                                : self.NumberOf(counterpart);
}

Result<ObjectHandle> SimulationCopier::ResolveReference(uint32 wire, bool, void* user) noexcept {
    const auto& handles = static_cast<SimulationCopier*>(user)->handles_;
    return wire == 0 || wire > handles.Size()
               ? Result<ObjectHandle>::Failure(ErrorCode::CorruptData)
               : Result<ObjectHandle>::Success(handles[wire - 1]);
}

ObjectHandle SimulationCopier::Counterpart(ObjectHandle object) noexcept {
    if (!object.IsNull() && object == game_.MainLevel()) {
        return edit_.MainLevel();
    }

    // 이름으로 찾는다. Tryout의 본문은 Entity ID와 컴포넌트 이름을 그대로 옮긴다.
    auto ref = game_.MakeEntityRef(allocator_, object);
    const ObjectHandle found = ref ? edit_.Resolve(ref.Value()) : ObjectHandle();
    return found.IsNull() || edit_.IsPendingDestroy(found) ? ObjectHandle() : found;
}

Result<void> SimulationCopier::ListComponents(ObjectHandle actor) noexcept {
    components_.Clear();
    auto count = game_.GetComponents(actor, {});
    if (!count) {
        // 비교하는 동안 사라질 수는 없다. 볼 수 없는 Actor는 컴포넌트가 없는 것으로 둔다.
        return Result<void>::Success();
    }

    if (auto resized = components_.TryResize(count.Value()); !resized) {
        return resized;
    }

    if (count = game_.GetComponents(actor, components_.View()); !count) {
        components_.Clear();
    }

    return Result<void>::Success();
}

Result<uint32> SimulationCopier::NumberOf(ObjectHandle object) noexcept {
    if (const uint32* const found = numbers_.Find(object); found != nullptr) {
        return Result<uint32>::Success(*found);
    }

    if (auto pushed = handles_.TryPushBack(object); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    const uint32 number = static_cast<uint32>(handles_.Size());
    if (auto added = numbers_.InsertOrAssign(object, number); !added) {
        (void)handles_.TryPopBack();
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(number);
}

bool SimulationCopier::IsKeptField(const TypeSchema& schema, const FieldSchema& field,
                                   Span<const Guid> all, ObjectHandle target) noexcept {
    // 게임의 본문은 쿠킹한 것이라 EditorOnly 값이 없다.
    if (!detail::IsCapturedField(field) || HasFlag(field.flags, FieldFlags::EditorOnly) ||
        HasFlag(field.flags, FieldFlags::DuplicateTransient) ||
        field.id == schema.subobjectListField) {
        return false;
    }

    // 여러 필드를 함께 고치는 검사는 화면에 내놓지 않은 필드도 받으므로 여기서 거른다.
    if (field.editor == nullptr || field.editor->exposure != EditExposure::Edit) {
        return false;
    }

    // Inspector에서 이 인스턴스에 쓸 수 있는 필드만이다. 조건(EnableIf) 필드도 함께 옮기므로 조건은
    // 보지 않는다.
    const PathStep step{.fieldId = field.id};
    CommandResult refused;
    return CheckField(document_, edit_.Objects(), edit_.Access(), allocator_,
                      Span<const ObjectHandle>(&target, 1),
                      PropertyPath{.steps = Span<const PathStep>(&step, 1)}, EditOrigin::User,
                      refused, all);
}

bool SimulationCopier::MovesInWorld(ObjectHandle object, ObjectHandle target) noexcept {
    if (edit_.GetComponentAnchor(target) || game_.GetComponentAnchor(object)) {
        return true;
    }

    const auto parentOf = [](World& world, ObjectHandle component) noexcept {
        auto parent = world.With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        return parent ? parent.Value() : ObjectHandle();
    };
    const ObjectHandle gameParent = parentOf(game_, object);
    const ObjectHandle editParent = parentOf(edit_, target);
    if (gameParent.IsNull() || editParent.IsNull()) {
        return !(gameParent.IsNull() && editParent.IsNull());
    }

    if (Counterpart(gameParent) != editParent) {
        return true;
    }

    String socket(allocator_);
    const auto copied =
        game_.With<SceneComponent>(object, [&socket](SceneComponent& scene) noexcept {
            return socket.TryAssign(scene.AttachSocketName());
        });
    const auto same = edit_.With<SceneComponent>(target, [&socket](SceneComponent& scene) noexcept {
        return scene.AttachSocketName() == socket.View();
    });
    return !copied || !same || !same.Value();
}

Result<bool> SimulationCopier::PlaceInWorld(ObjectHandle object, ObjectHandle target,
                                            Transform& relative) noexcept {
    const auto worldOf = [](World& world, ObjectHandle component) noexcept {
        return world.With<SceneComponent>(component, [](SceneComponent& scene) noexcept {
            Transform at = scene.WorldTransformOrComponents();
            at.scale = scene.WorldScale3D();
            return at;
        });
    };
    const auto wanted = worldOf(game_, object);
    const auto current = worldOf(edit_, target);
    if (!wanted || !current) {
        return Result<bool>::Failure(wanted ? current.Error() : wanted.Error());
    }

    const Transform& to = wanted.Value();
    const Transform& from = current.Value();
    if (SamePlace(from, to)) {
        return Result<bool>::Success(false);
    }

    auto placed = edit_.With<SceneComponent>(target, [&to, &from](SceneComponent& scene) noexcept {
        auto made = scene.TryRelativeTransformForWorld(to.translation, to.rotation);
        if (made) {
            // 부모의 크기는 그대로이므로 상대 크기는 월드 크기의 비만큼 바뀐다.
            Vec3d& scale = made.Value().scale;
            scale.x = from.scale.x != 0.0 ? scale.x * to.scale.x / from.scale.x : scale.x;
            scale.y = from.scale.y != 0.0 ? scale.y * to.scale.y / from.scale.y : scale.y;
            scale.z = from.scale.z != 0.0 ? scale.z * to.scale.z / from.scale.z : scale.z;
        }

        return made;
    });
    if (!placed) {
        return Result<bool>::Failure(placed.Error());
    }

    relative = placed.Value();
    return Result<bool>::Success(true);
}

Result<void> SimulationCopier::Compare(ObjectHandle object, ObjectHandle target, bool firstOnly,
                                       SimulationDifference& out) noexcept {
    auto gameType = game_.Objects().AcquireType(game_.Access(), object);
    if (!gameType) {
        return Result<void>::Failure(gameType.Error());
    }

    auto editType = edit_.Objects().AcquireType(edit_.Access(), target);
    if (!editType) {
        return Result<void>::Failure(editType.Error());
    }

    // 도는 동안 클래스를 다시 만들었거나 고친 것은 값의 뜻이 다를 수 있다.
    const TypeSchema& schema = editType.Value().Schema();
    if (gameType.Value().Id() != editType.Value().Id() ||
        gameType.Value().Schema().version != schema.version) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const usize count = schema.fields.Size();
    Array<Guid> all(allocator_);
    Array<Guid> left(allocator_);
    Array<const FieldSchema*> kept(allocator_);
    if (!all.TryReserve(count) || !left.TryReserve(count) || !kept.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const FieldSchema& field : schema.fields) {
        (void)all.TryPushBack(field.id);
    }

    Guid placement{};
    const bool scene = editType.Value().IsNativeA(NativeTypeKey<SceneComponent>());
    for (const FieldSchema& field : schema.fields) {
        if (!IsKeptField(schema, field, all.View(), target)) {
            (void)left.TryPushBack(field.id);
        } else if (scene && FieldNameOf(field) == RelativeTransformFieldName &&
                   MovesInWorld(object, target)) {
            placement = field.id;
            out.movesInWorld = true;
            (void)left.TryPushBack(field.id);
        } else {
            (void)kept.TryPushBack(&field);
        }
    }

    ObjectRecordReferences references;
    references.user = this;
    references.number = &SimulationCopier::NumberGameReference;
    ObjectRecordOptions options;
    options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    options.skipFields = left.View();
    auto gameRecord = EncodeObjectRecord(allocator_, game_.Objects(), game_.Access(), object,
                                         references, options);
    if (!gameRecord) {
        return Result<void>::Failure(gameRecord.Error());
    }

    references.number = &SimulationCopier::NumberEditReference;
    auto editRecord = EncodeObjectRecord(allocator_, edit_.Objects(), edit_.Access(), target,
                                         references, options);
    if (!editRecord) {
        return Result<void>::Failure(editRecord.Error());
    }

    RecordUnitIndex gameUnits(allocator_);
    RecordUnitIndex editUnits(allocator_);
    if (auto opened = gameUnits.Open(gameRecord.Value().View()); !opened) {
        return opened;
    }

    if (auto opened = editUnits.Open(editRecord.Value().View()); !opened) {
        return opened;
    }

    RecordBuilder changed(allocator_, schema.id, schema.version);
    const auto add = [&](const Guid& field, uint32 wireType,
                         Span<const uint8> payload) noexcept -> Result<void> {
        if (auto pushed = out.fields.TryPushBack(field); !pushed) {
            return pushed;
        }

        return changed.AddField(field, wireType, payload);
    };

    for (const FieldSchema* const field : kept) {
        RecordUnit from;
        RecordUnit to;
        bool inGame = false;
        bool inEdit = false;
        const Span<const Guid> path(&field->id, 1);
        if (auto found = gameUnits.Find(path, from, inGame); !found) {
            return found;
        }

        if (auto found = editUnits.Find(path, to, inEdit); !found) {
            return found;
        }

        if (!inGame || (inEdit && from.wireType == to.wireType &&
                        SameSimulationBytes(from.payload, to.payload))) {
            continue;
        }

        bool lost = false;
        auto visited = VisitUnitReferenceSlots(
            allocator_, edit_.Objects().Types(), editType.Value(), path, ReferenceUnitSlot::Whole,
            from.wireType, from.payload, &FindLostReference, &lost);
        if (!visited) {
            return Result<void>::Failure(visited.Error());
        }

        if (lost) {
            ++out.skipped;
            if (!firstOnly) {
                Log::Info(LogEditorBackend,
                          "Keep Simulation Changes left '{Field}' of object #{Slot} unchanged; it "
                          "refers to something that exists only in the running game",
                          FieldNameOf(*field), target.slot);
            }

            continue;
        }

        if (auto added = add(field->id, from.wireType, from.payload); !added) {
            return added;
        }

        if (firstOnly) {
            return Result<void>::Success();
        }
    }

    if (firstOnly && out.movesInWorld) {
        Transform relative;
        auto moved = PlaceInWorld(object, target, relative);
        if (!moved) {
            return Result<void>::Failure(moved.Error());
        }

        return moved.Value() ? out.fields.TryPushBack(placement) : Result<void>::Success();
    }

    if (out.fields.IsEmpty()) {
        return Result<void>::Success();
    }

    auto built = changed.Build();
    if (!built) {
        return Result<void>::Failure(built.Error());
    }

    out.record = Move(built.Value());
    return Result<void>::Success();
}

Result<void> SimulationCopier::Capture(ObjectHandle target, const SimulationDifference& difference,
                                       TransactionTarget& values, uint32& skipped) noexcept {
    ObjectRegistry& registry = edit_.Objects();
    const ObjectAccessContext& access = edit_.Access();
    auto type = registry.AcquireType(access, target);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    // 게임 쪽 Record에는 struct 안의 EditorOnly 멤버가 없다. 편집 값 위에 덮어써 그 멤버를 지킨다.
    const TypeSchema& schema = type.Value().Schema();
    Array<Guid> left(allocator_);
    for (const FieldSchema& field : schema.fields) {
        if (difference.fields.Find(field.id) == Array<Guid>::NotFound) {
            if (auto pushed = left.TryPushBack(field.id); !pushed) {
                return pushed;
            }
        }
    }

    ObjectRecordReferences numbers;
    numbers.number = &SimulationCopier::NumberEditReference;
    numbers.user = this;
    ObjectRecordOptions options;
    options.skipFields = left.View();
    auto base = EncodeObjectRecord(allocator_, registry, access, target, numbers, options);
    if (!base) {
        return Result<void>::Failure(base.Error());
    }

    RootRef<Object> held[1];
    {
        auto permit = edit_.BeginExternalCreation();
        if (!permit) {
            return Result<void>::Failure(permit.Error());
        }

        auto context = permit.Value().CreateContext(allocator_);
        if (!context) {
            return Result<void>::Failure(context.Error());
        }

        ConstructionContext& transaction = *context.Value();
        auto made = transaction.Create<Object>(type.Value().Id());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        PartialRecordReferences references;
        references.resolve = &SimulationCopier::ResolveReference;
        references.user = this;
        const Span<const uint8> records[] = {base.Value().View(), difference.record.View()};
        for (const Span<const uint8> record : records) {
            if (auto applied =
                    ApplyPartialRecord(allocator_, transaction, made.Value(), record, references);
                !applied) {
                return applied;
            }
        }

        const ObjectHandle roots[] = {made.Value()};
        if (auto committed = transaction.Commit(roots, held); !committed) {
            return committed;
        }
    }

    const ObjectHandle source = held[0].Handle();
    Result<void> captured = Result<void>::Success();
    for (const Guid& field : difference.fields) {
        TransactionField value(allocator_);
        captured = detail::CaptureField(allocator_, registry, access, source, field, value);
        if (!captured && captured.Error() != ErrorCode::OutOfMemory) {
            const FieldSchema& declared = schema.fields[type.Value().FieldIndex(field)];
            Log::Warning(LogEditorBackend,
                         "Keep Simulation Changes could not copy '{Field}' of object #{Slot} "
                         "({Error})",
                         FieldNameOf(declared), target.slot, ErrorCodeName(captured.Error()));
            ++skipped;
            captured = Result<void>::Success();
            continue;
        }

        if (captured) {
            captured = values.fields.TryPushBack(Move(value));
        }

        if (!captured) {
            break;
        }
    }

    edit_.DiscardUnadopted(held);
    return captured;
}

Result<uint32> SimulationCopier::Write(ObjectHandle target, SimulationDifference& difference,
                                       uint32& skipped) noexcept {
    TransactionTarget values(allocator_);
    values.object = target;
    if (auto captured = Capture(target, difference, values, skipped); !captured) {
        return Result<uint32>::Failure(captured.Error());
    }

    if (values.fields.IsEmpty()) {
        return Result<uint32>::Success(0);
    }

    const usize count = values.fields.Size();
    Array<PathStep> steps(allocator_);
    Array<EditItem> items(allocator_);
    if (!steps.TryReserve(count) || !items.TryReserve(count)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    for (const TransactionField& field : values.fields) {
        (void)steps.TryPushBack(PathStep{.fieldId = field.field});
        (void)items.TryPushBack(EditItem{
            .path = PropertyPath{.steps = Span<const PathStep>(&steps[steps.Size() - 1], 1)},
            .kind = EditChangeKind::Committed});
    }

    TransactionHistory& history = document_.History();
    SimulationWrite write{.allocator = allocator_,
                          .history = history,
                          .values = values,
                          .recordFailures = history.RecordFailures()};
    const EditRequest request{.objects = Span<const ObjectHandle>(&target, 1),
                              .items = items.View(),
                              .origin = EditOrigin::User};
    auto edited =
        EditObjects(history.Registry(), history.Access(), request, &WriteSimulationValues, &write);
    if (!edited) {
        return Result<uint32>::Failure(edited.Error());
    }

    if (edited.Value().written == 0) {
        const ErrorCode error = edited.Value().firstError;
        return Result<uint32>::Failure(error != ErrorCode::None ? error
                                                                : ErrorCode::PermissionDenied);
    }

    return Result<uint32>::Success(static_cast<uint32>(count));
}

Result<uint32> SimulationCopier::CopyObject(ObjectHandle object, usize actor,
                                            uint32& skipped) noexcept {
    const ObjectHandle target = Counterpart(object);
    if (target.IsNull()) {
        return Result<uint32>::Success(0);
    }

    SimulationDifference difference(allocator_);
    Result<uint32> written = Result<uint32>::Success(0);
    auto compared = Compare(object, target, false, difference);
    skipped += difference.skipped;
    if (!compared) {
        written = Result<uint32>::Failure(compared.Error());
    } else if (!difference.fields.IsEmpty()) {
        written = Write(target, difference, skipped);
    }

    // 나머지 값을 쓰지 못했어도 자리는 옮긴다.
    if (compared && difference.movesInWorld) {
        if (auto pushed = placements_.TryPushBack({.object = object, .actor = actor}); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    if (written) {
        return written;
    }

    return PassFailure(target, written.Error(), difference.fields.Size(), skipped);
}

Result<uint32> SimulationCopier::PassFailure(ObjectHandle target, ErrorCode error, usize fields,
                                             uint32& skipped) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<uint32>::Failure(error);
    }

    Log::Warning(LogEditorBackend,
                 "Keep Simulation Changes could not copy object #{Slot} ({Error})", target.slot,
                 ErrorCodeName(error));
    skipped += static_cast<uint32>(fields);
    return Result<uint32>::Success(0);
}

Result<void> SimulationCopier::CopyPlacements(Span<uint32> properties, uint32& skipped) noexcept {
    uint32 deepest = 0;
    for (SimulationPlacement& placement : placements_) {
        ObjectHandle above = Counterpart(placement.object);
        while (!above.IsNull()) {
            const auto parent = edit_.With<SceneComponent>(
                above, [](SceneComponent& scene) noexcept { return scene.Parent(); });
            above = parent ? parent.Value() : ObjectHandle();
            placement.depth += above.IsNull() ? 0 : 1;
        }

        deepest = math::Max(deepest, placement.depth);
    }

    for (uint32 depth = 0; depth <= deepest; ++depth) {
        // 쓴 상대 변환은 미룬 효과가 돌아야 자식의 월드 자리에 보인다.
        edit_.FlushDeferredEditEffects();
        for (const SimulationPlacement& placement : placements_) {
            if (placement.depth != depth) {
                continue;
            }

            auto copied = CopyPlacement(placement.object, skipped);
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            properties[placement.actor] += copied.Value();
        }
    }

    edit_.FlushDeferredEditEffects();
    return Result<void>::Success();
}

Result<uint32> SimulationCopier::CopyPlacement(ObjectHandle object, uint32& skipped) noexcept {
    const ObjectHandle target = Counterpart(object);
    if (target.IsNull()) {
        return Result<uint32>::Success(0);
    }

    Transform relative;
    const auto moved = PlaceInWorld(object, target, relative);
    if (!moved) {
        return PassFailure(target, moved.Error(), 1, skipped);
    }

    if (!moved.Value()) {
        return Result<uint32>::Success(0);
    }

    SimulationDifference difference(allocator_);
    if (auto encoded = EncodePlacement(target, relative, difference); !encoded) {
        return PassFailure(target, encoded.Error(), 1, skipped);
    }

    auto written = Write(target, difference, skipped);
    if (written) {
        return written;
    }

    return PassFailure(target, written.Error(), 1, skipped);
}

Result<void> SimulationCopier::EncodePlacement(ObjectHandle target, const Transform& relative,
                                               SimulationDifference& out) noexcept {
    auto type = edit_.Objects().AcquireType(edit_.Access(), target);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const TypeSchema& schema = type.Value().Schema();
    for (const FieldSchema& field : schema.fields) {
        if (FieldNameOf(field) != RelativeTransformFieldName) {
            continue;
        }

        auto value = edit_.Objects().Types().AcquireValueType(field.value.type, TypeKind::Struct);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        auto encoded =
            SaveStructRecord(allocator_, edit_.Objects(), edit_.Access(), value.Value(), &relative);
        if (!encoded) {
            return Result<void>::Failure(encoded.Error());
        }

        RecordBuilder changed(allocator_, schema.id, schema.version);
        if (auto added = changed.AddField(field.id, static_cast<uint32>(WireType::Record),
                                          encoded.Value().View());
            !added) {
            return added;
        }

        auto built = changed.Build();
        if (!built) {
            return Result<void>::Failure(built.Error());
        }

        out.record = Move(built.Value());
        return out.fields.TryPushBack(field.id);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace

Result<SimulationChanges> KeepSimulationChanges(Allocator& allocator, WorldDocument& document,
                                                World& game,
                                                Span<const ObjectHandle> gameActors) noexcept {
    using Out = Result<SimulationChanges>;
    TransactionHistory& history = document.History();
    if (auto entered = history.CheckCommandEntry(); !entered) {
        return Out::Failure(entered.Error());
    }

    if (history.IsOpen()) {
        return Out::Failure(ErrorCode::Busy);
    }

    if (document.IsReadOnly()) {
        return Out::Failure(ErrorCode::PermissionDenied);
    }

    // 앞선 편집이 미룬 효과가 남으면 월드 자리가 옛것이다.
    document.GetWorld().FlushDeferredEditEffects();
    SimulationCopier copier(allocator, document, game);
    if (auto collected = copier.CollectActors(gameActors); !collected) {
        return Out::Failure(collected.Error());
    }

    auto begun = history.Begin(KeepSimulationChangesTitle);
    if (!begun) {
        return Out::Failure(begun.Error());
    }

    SimulationChanges changes;
    auto kept = copier.Keep(changes);
    CloseScope(history, begun.Value());
    return kept ? Out::Success(changes) : Out::Failure(kept.Error());
}

bool HasSimulationChanges(Allocator& allocator, WorldDocument& document, World& game,
                          Span<const ObjectHandle> gameActors) noexcept {
    if (document.IsReadOnly() || document.History().IsOpen() ||
        !document.History().CheckCommandEntry()) {
        return false;
    }

    SimulationCopier copier(allocator, document, game);
    if (!copier.CollectActors(gameActors)) {
        return false;
    }

    auto found = copier.HasChanges();
    return found && found.Value();
}

} // namespace rocks::editor
