#include <Base/Compiler.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogContext.h>
#include <Platform/Fatal.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Meta/EditorMetadata.h>
#include <ObjectSerialization/ClassDefaults.h>
#endif

// Actor 재생성 도우미다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.38절 EI6c3 — hot reload R3,
// UE FActorReplacementHelper·ReplaceActorHelper·ApplyAttachments 대응).
namespace rocks {

namespace {

// 부모 자식 목록 안 child의 자리다(없으면 목록 길이 — RestoreAttachment가 끝으로 둔다).
usize RegenerationChildPosition(Span<const ObjectHandle> children, ObjectHandle child) noexcept {
    for (usize position = 0; position < children.Size(); ++position) {
        if (children[position] == child) {
            return position;
        }
    }

    return children.Size();
}

#if ROCKS_WITH_EDITOR_DATA
// 재생성이 옮기는 엔진 필드인지다(ScriptRuntime 31장 32.50절 c5b-D1·32.52절 정정): 스크립트 외부
// 필드(VM이 옮긴다)·Transient·이벤트·소유 구조 필드(선언 subobject 소유·목록·Root·부착 — 새
// graph가 만든다)·엔진이 유지하는 상태 필드(ReadOnly이고 편집 노출이 Edit가 아님)는 뺀다.
bool RegenerationCarriesField(const TypeLease& lease, usize index) noexcept {
    const TypeSchema& schema = lease.Schema();
    const FieldSchema& field = schema.fields[index];
    const RuntimeFieldOps* ops = lease.FieldOps(index);
    if (field.kind == FieldKind::Event || ops == nullptr || ops->external != nullptr ||
        HasFlag(field.flags, FieldFlags::Transient)) {
        return false;
    }

    if (field.id == schema.subobjectListField || field.id == schema.subobjectRootField ||
        field.id == schema.subobjectAttachField) {
        return false;
    }

    for (const SubobjectSchema& subobject : schema.subobjects) {
        if (subobject.id == field.id) {
            return false;
        }
    }

    const bool edited = field.editor != nullptr && field.editor->exposure == EditExposure::Edit;
    return edited || !HasFlag(field.flags, FieldFlags::ReadOnly);
}

ActorRegenerationFieldShape RegenerationShapeOf(const FieldSchema& field) noexcept {
    ActorRegenerationFieldShape shape;
    shape.id = field.id;
    shape.kind = field.kind;
    shape.value = field.value;
    shape.element = field.element;
    shape.key = field.key;
    shape.maxElements = field.maxElements;
    return shape;
}

bool RegenerationSameValueType(const ValueType& left, const ValueType& right) noexcept {
    return left.kind == right.kind && left.type == right.type;
}

// lease 타입에 shape와 같은 FieldId·같은 모양의 옮길 필드가 있는지다(c5b-D2).
bool RegenerationFieldFits(const TypeLease& lease,
                           const ActorRegenerationFieldShape& shape) noexcept {
    const usize index = lease.FieldIndex(shape.id);
    if (index == TypeLease::NoField || !RegenerationCarriesField(lease, index)) {
        return false;
    }

    const FieldSchema& field = lease.Schema().fields[index];
    return field.kind == shape.kind && RegenerationSameValueType(field.value, shape.value) &&
           RegenerationSameValueType(field.element, shape.element) &&
           RegenerationSameValueType(field.key, shape.key) &&
           field.maxElements == shape.maxElements;
}

// object 하나의 옮길 엔진 필드를 분리한다(기준과 다른 최상위 필드 — 기준이 없으면 옮길 필드 전부).
// 옮길 필드가 있으면 out 끝에 붙인다(분리할 수 없는 필드는 unrecorded로 센다).
Result<void> RegenerationCaptureObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle object, Array<ActorRegenerationFields>& out,
                                       uint32& unrecorded, StringView world) noexcept {
    Allocator& allocator = out.GetAllocator();
    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    auto baseline = AcquireObjectBaseline(registry, access, object,
                                          ClassDefaultsConfiguration::Editor, allocator);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    Array<PropertyPathBuffer> changed(allocator);
    const bool compared = baseline.Value().baseline.present;
    if (compared) {
        if (auto found = FindChangedFields(registry, access, object, baseline.Value().baseline,
                                           allocator, changed);
            !found) {
            return found;
        }
    }

    ActorRegenerationFields entry(allocator);
    entry.object = object;
    const TypeSchema& schema = lease.Value().Schema();
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        if (!RegenerationCarriesField(lease.Value(), index)) {
            continue;
        }

        const PathStep step{field.id, 0, PathSelector::None};
        if (compared &&
            !ChangedFieldsTouch(changed.View(), PropertyPath{Span<const PathStep>(&step, 1), {}})) {
            continue;
        }

        auto box = UniquePtr<DetachedValue>::TryMake(allocator, registry.ObjectAllocator());
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        auto captured = CaptureUndoValue(registry, access, object, field.id, *box.Value());
        if (captured) {
            if (!entry.valueShapes.TryPushBack(RegenerationShapeOf(field)) ||
                !entry.values.TryPushBack(Move(box.Value()))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        if (captured.Error() != ErrorCode::Unsupported) {
            return captured;
        }

        auto references =
            UniquePtr<UndoReferenceValue>::TryMake(allocator, registry.ObjectAllocator());
        if (!references) {
            return Result<void>::Failure(references.Error());
        }

        auto recorded =
            CaptureUndoReferences(registry, access, object, field.id, *references.Value());
        if (recorded) {
            if (!entry.referenceShapes.TryPushBack(RegenerationShapeOf(field)) ||
                !entry.references.TryPushBack(Move(references.Value()))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        if (recorded.Error() != ErrorCode::Unsupported) {
            return recorded;
        }

        ++unrecorded;
        Log::Warning(
            LogWorld,
            "Field {Field} of object #{Object} in World {World} cannot be carried to its "
            "regenerated object (it holds strong references inside a value); the new object "
            "keeps its default",
            StringView(field.name.Data(), field.name.Size()), object.slot, world);
    }

    if (entry.values.IsEmpty() && entry.references.IsEmpty()) {
        return Result<void>::Success();
    }

    return out.TryPushBack(Move(entry)) ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// actor와 그 선언 subobject(너비 우선 — 선언 subobject의 선언 subobject 포함)의 엔진 필드를
// 분리한다.
Result<void> RegenerationCaptureFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle actor, Array<ActorRegenerationFields>& out,
                                       uint32& unrecorded, StringView world) noexcept {
    Allocator& allocator = out.GetAllocator();
    Array<ObjectHandle> graph(allocator);
    Array<DeclaredSubobjectValue> parts(allocator);
    if (!graph.TryPushBack(actor) || !parts.TryResize(MaxClassSubobjects)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < graph.Size(); ++at) {
        auto read = registry.ReadDeclaredSubobjects(access, graph[at], parts.View());
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        for (usize index = 0; index < read.Value(); ++index) {
            if (!parts[index].object.IsNull() && !graph.TryPushBack(parts[index].object)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    for (const ObjectHandle object : graph) {
        if (auto captured =
                RegenerationCaptureObject(registry, access, object, out, unrecorded, world);
            !captured) {
            return captured;
        }
    }

    return Result<void>::Success();
}

// 기록한 엔진 필드를 remap한 새 객체마다 쓴다(c5b-D3·D5, 32.56절 c5b2-D1·D2): 값 필드는 한
// 묶음으로, 강한 참조 필드는 필드마다 따로 쓴다 — 참조 대상이 끝난 객체(짝 없는 부분)인 필드는 그
// 필드만 버리고(Warning) 나머지는 옮긴다. 쓰기 실패는 그 필드들을 잃는다(Error).
void RegenerationAssignFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Array<ActorRegenerationFields>& fields, ActorRegenerationRemap remap,
                              void* user, ActorRegenerationFieldOutcome& outcome,
                              StringView world) noexcept {
    Allocator& allocator = fields.GetAllocator();
    Array<Guid> valueIds(allocator);
    Array<DetachedValue*> boxes(allocator);
    for (ActorRegenerationFields& entry : fields) {
        const uint32 total = static_cast<uint32>(entry.values.Size() + entry.references.Size());
        const ObjectHandle target = remap(user, entry.object);
        if (target.IsNull() || target == entry.object) {
            outcome.dropped += total;
            continue;
        }

        auto lease = registry.AcquireType(access, target);
        valueIds.Clear();
        boxes.Clear();
        const bool reserved = lease && valueIds.TryReserve(entry.values.Size()) &&
                              boxes.TryReserve(entry.values.Size());
        if (!reserved) {
            outcome.lost += total;
            Log::Error(LogWorld,
                       "Engine fields of regenerated object #{Object} in World {World} were not "
                       "carried from #{Old} ({Error}); it keeps its defaults",
                       target.slot, world, entry.object.slot,
                       StringView(ErrorCodeName(lease ? ErrorCode::OutOfMemory : lease.Error())));
            continue;
        }

        for (usize index = 0; index < entry.values.Size(); ++index) {
            if (!RegenerationFieldFits(lease.Value(), entry.valueShapes[index])) {
                ++outcome.dropped;
                continue;
            }

            static_cast<void>(valueIds.TryPushBack(entry.valueShapes[index].id)); // 예약했다
            static_cast<void>(boxes.TryPushBack(entry.values[index].Get()));
        }

        if (!valueIds.IsEmpty()) {
            const UndoTarget written{target, valueIds.View(), boxes.View(), {}, {}};
            if (auto assigned = AssignDetachedValues(registry, access, written); !assigned) {
                outcome.lost += static_cast<uint32>(valueIds.Size());
                Log::Error(LogWorld,
                           "Engine value fields of regenerated object #{Object} in World {World} "
                           "were not carried from #{Old} ({Error}); they keep their defaults",
                           target.slot, world, entry.object.slot,
                           StringView(ErrorCodeName(assigned.Error())));
            } else {
                outcome.written += static_cast<uint32>(valueIds.Size());
            }
        }

        for (usize index = 0; index < entry.references.Size(); ++index) {
            const ActorRegenerationFieldShape& shape = entry.referenceShapes[index];
            if (!RegenerationFieldFits(lease.Value(), shape)) {
                ++outcome.dropped;
                continue;
            }

            // 묶음의 옛 객체(끝났다)는 새 객체로 — 게시가 새 대상을 다시 확인한다.
            UndoReferenceValue* const record = entry.references[index].Get();
            static_cast<void>(record->ReplaceTargets(remap, user));
            const UndoTarget written{target,
                                     {},
                                     {},
                                     Span<const Guid>(&shape.id, 1),
                                     Span<UndoReferenceValue* const>(&record, 1)};
            auto assigned = AssignDetachedValues(registry, access, written);
            if (assigned) {
                ++outcome.written;
                continue;
            }

            const Span<const char> name =
                lease.Value().Schema().fields[lease.Value().FieldIndex(shape.id)].name;
            const ErrorCode error = assigned.Error();
            if (error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed) {
                ++outcome.dropped;
                Log::Warning(LogWorld,
                             "Field {Field} of regenerated object #{Object} in World {World} "
                             "refers to an ended object that was not regenerated; it keeps its "
                             "default ({Error})",
                             StringView(name.Data(), name.Size()), target.slot, world,
                             StringView(ErrorCodeName(error)));
                continue;
            }

            ++outcome.lost;
            Log::Error(LogWorld,
                       "Field {Field} of regenerated object #{Object} in World {World} was not "
                       "carried from #{Old} ({Error}); it keeps its default",
                       StringView(name.Data(), name.Size()), target.slot, world, entry.object.slot,
                       StringView(ErrorCodeName(error)));
        }
    }
}
#endif

// 붙이려던 자식이 이미 끝났다는 오류다(묶음에서 잃은 item의 옛 객체 — 31장 32.67절 c5d3-D1).
bool RegenerationChildEnded(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

} // namespace

#if ROCKS_WITH_EDITOR_DATA
namespace detail {

Result<void> CaptureCarriedFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, Array<ActorRegenerationFields>& out,
                                  uint32& unrecorded, StringView world) noexcept {
    return RegenerationCaptureObject(registry, access, object, out, unrecorded, world);
}

void AssignCarriedFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                         Array<ActorRegenerationFields>& fields, ActorRegenerationRemap remap,
                         void* user, ActorRegenerationFieldOutcome& outcome,
                         StringView world) noexcept {
    RegenerationAssignFields(registry, access, fields, remap, user, outcome, world);
}

} // namespace detail
#endif

Result<void> World::CaptureLostParentPlacement(ObjectHandle child, ObjectHandle parent,
                                               LostParentPlacement& out) noexcept {
    out = LostParentPlacement{};
    if (parent.IsNull()) {
        return Result<void>::Success();
    }

    auto owner =
        With<Component>(parent, [](Component& value) noexcept { return value.GetOwner(); });
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    out.actor = owner.Value();
    auto root = With<Actor>(out.actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    out.root = root.Value();
    out.keepSocket = parent == out.root;
    Transform rootWorld;
    if (!out.root.IsNull()) {
        auto read = With<SceneComponent>(out.root, [&rootWorld](SceneComponent& scene) noexcept {
            rootWorld = scene.WorldTransformOrComponents();
        });
        if (!read) {
            return read;
        }
    }

    const bool direct = out.keepSocket;
    return With<SceneComponent>(child, [&out, &rootWorld, direct](SceneComponent& scene) noexcept {
        const Transform stored = scene.RelativeTransform();
        const Transform placed = scene.WorldTransformOrComponents();
        const Transform3d local =
            placed.ToTransform3d().RelativeToDiscardShear(rootWorld.ToTransform3d());
        const auto keepAbsolute = [&scene, &stored](const Transform& value) noexcept {
            return Transform(scene.IsAbsoluteRotation() ? stored.rotation : value.rotation,
                             scene.IsAbsoluteLocation() ? stored.translation : value.translation,
                             scene.IsAbsoluteScale() ? stored.scale : value.scale);
        };
        out.world = keepAbsolute(placed);
        out.relative =
            direct ? stored
                   : keepAbsolute(Transform(local.rotation, local.translation, local.scale));
    });
}

Result<void> World::RestoreRegenerationAttachment(ObjectHandle child, ObjectHandle parent,
                                                  StringView socket, const Transform& relative,
                                                  usize index, const LostParentPlacement& lost,
                                                  ActorRegenerationRemap remap,
                                                  void* user) noexcept {
    const auto attach = [&](ObjectHandle target, StringView name, const Transform& value) noexcept {
        return With<SceneComponent>(child, [&](SceneComponent& scene) noexcept {
            return scene.RestoreAttachment(target, name, value, index);
        });
    };
    if (parent.IsNull()) {
        return attach(parent, StringView(), relative);
    }

    // 부모의 Actor는 새 객체가 되었는데 부모는 짝이 없으면 새 revision이 그 부모를 잃었다.
    const ObjectHandle mapped = remap(user, parent);
    const ObjectHandle actor = lost.actor.IsNull() ? lost.actor : remap(user, lost.actor);
    if (!mapped.IsNull() && (mapped != parent || actor == lost.actor)) {
        return attach(mapped, socket, relative);
    }

    // 실행 중에 정한 root는 그 부분의 되쓰기가 아직 두지 않았을 수 있으므로 짝을 먼저 본다.
    ObjectHandle root = lost.root.IsNull() ? lost.root : remap(user, lost.root);
    if (root == lost.root) {
        auto current =
            With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        root = current ? current.Value() : ObjectHandle{};
    }

    if (!root.IsNull()) {
        // Static은 Static에만 붙는다(AttachTo와 같다).
        const auto isStatic = [this](ObjectHandle component) noexcept {
            auto mobility = With<SceneComponent>(
                component, [](SceneComponent& scene) noexcept { return scene.Mobility(); });
            return mobility && mobility.Value() == ComponentMobility::Static;
        };
        if (!isStatic(child) || isStatic(root)) {
            auto attached = attach(root, lost.keepSocket ? socket : StringView(), lost.relative);
            // 순환이면 떼어 둔다.
            if (attached || attached.Error() != ErrorCode::InvalidArgument) {
                return attached;
            }
        }
    }

    LogContextScope context("World", Name());
    Log::Warning(LogWorld,
                 "Regenerated Actor #{Actor} has no root that component #{Child} can attach to; "
                 "its old parent #{Parent} is gone, so it is detached where it was",
                 actor.slot, child.slot, parent.slot);
    return attach(ObjectHandle{}, StringView(), lost.world);
}

Result<void> World::CaptureActorRegeneration(ObjectHandle actor,
                                             ActorRegenerationRecord& record) noexcept {
    record.Clear();
    const ActorRecord* entry = FindActorRecord(actor);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (entry->state == ActorState::Constructed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto fail = [&record](ErrorCode error) noexcept {
        record.Clear();
        return Result<void>::Failure(error);
    };

    ObjectAccessScope scope(Access());
    auto type = objects_.AcquireType(Access(), actor);
    if (!type) {
        return fail(type.Error());
    }

    record.actor = actor;
    record.type = type.Value().Id();
    record.level = entry->level;
    auto read = With<Actor>(actor, [&record](Actor& value) noexcept {
        record.entityGuid = value.GetEntityGuid();
        record.owner = value.Owner();
        record.instigator = value.Instigator();
        record.enabled = value.IsEnabled();
        record.replication = value.Replication();
        record.root = value.RootComponent();
    });
    if (!read) {
        return fail(read.Error());
    }

    if (!record.root.IsNull()) {
        auto rooted = With<SceneComponent>(record.root, [&record](SceneComponent& scene) noexcept {
            record.rootRelative = scene.RelativeTransform();
            record.parent = scene.Parent();
            return record.parentSocket.TryAssign(scene.AttachSocketName());
        });
        if (!rooted) {
            return fail(rooted.Error());
        }

        if (!record.parent.IsNull()) {
            const ObjectHandle root = record.root;
            auto placed =
                With<SceneComponent>(record.parent, [root](SceneComponent& scene) noexcept {
                    return RegenerationChildPosition(scene.Children(), root);
                });
            if (!placed) {
                return fail(placed.Error());
            }

            record.parentIndex = placed.Value();
            if (auto kept =
                    CaptureLostParentPlacement(record.root, record.parent, record.lostParent);
                !kept) {
                return fail(kept.Error());
            }
        }

        // 앵커(추적 인스턴스 최상위 root — 앵커 없음은 NotFound)와 frame이다(c6a-D3). 그 밖의 조회
        // 오류는 실패다(32.77절 c6a3-D5 — 조용히 앵커를 잃지 않는다).
        if (auto anchor = GetComponentAnchor(record.root)) {
            auto frame = GetComponentAnchorFrame(record.root);
            if (!frame) {
                return fail(frame.Error());
            }

            record.rootAnchored = true;
            record.rootAnchor = anchor.Value();
            record.rootAnchorFrame = frame.Value();
        } else if (anchor.Error() != ErrorCode::NotFound) {
            return fail(anchor.Error());
        }
    }

    // 이 Actor의 component에 붙은 다른 Actor의 component다. 자식 목록을 먼저 옮겨 두고(빌린 부모를
    // 쥔 채 자식을 빌리지 않는다) 소유 Actor를 읽는다.
    Array<ObjectHandle> children(allocator_);
    const usize componentCount = entry->components.Size();
    for (usize index = 0; index < componentCount; ++index) {
        const ActorRecord* current = FindActorRecord(actor);
        const ObjectHandle component = current->components[index];
        if (const ObjectHandle received = ChildActorOf(component); IsReceivedChildActor(received)) {
            if (auto kept = record.receivedChildren.TryPushBack({component, received}); !kept) {
                return fail(kept.Error());
            }
        }

        children.Clear();
        auto listed = With<SceneComponent>(component, [&children](SceneComponent& scene) noexcept {
            for (const ObjectHandle child : scene.Children()) {
                if (auto pushed = children.TryPushBack(child); !pushed) {
                    return pushed;
                }
            }

            return Result<void>::Success();
        });
        if (!listed) {
            // SceneComponent가 아닌 component는 자식이 없다.
            if (listed.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return fail(listed.Error());
        }

        for (usize position = 0; position < children.Size(); ++position) {
            const ObjectHandle child = children[position];
            auto owner =
                With<Component>(child, [](Component& value) noexcept { return value.GetOwner(); });
            if (!owner) {
                return fail(owner.Error());
            }

            // 이 Actor가 만든 자식 Actor는 새 Actor가 다시 만든다(EngineRuntime 47.4절). 서버에서
            // 받은 자식은 남는다.
            if (owner.Value() == actor ||
                (ParentActorOf(owner.Value()) == actor && !IsReceivedChildActor(owner.Value()))) {
                continue;
            }

            auto added = record.children.TryEmplaceBack(record.children.GetAllocator());
            if (!added) {
                return fail(added.Error());
            }

            ActorChildAttachment& attachment = *added.Value();
            attachment.child = child;
            attachment.parent = component;
            attachment.index = position;
            if (auto kept = CaptureLostParentPlacement(child, component, attachment.lost); !kept) {
                return fail(kept.Error());
            }

            auto copied =
                With<SceneComponent>(child, [&attachment](SceneComponent& scene) noexcept {
                    attachment.relative = scene.RelativeTransform();
                    return attachment.socket.TryAssign(scene.AttachSocketName());
                });
            if (!copied) {
                return fail(copied.Error());
            }
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto carried = RegenerationCaptureFields(objects_, Access(), actor, record.fields,
                                                 record.unrecordedFields, Name());
        !carried) {
        return fail(carried.Error());
    }
#endif

    return Result<void>::Success();
}

bool World::RegenerationPlaceAllowed() const noexcept {
    // 스크립트 프레임 끝 단계(그 단계의 hook 깊이 — 안의 hook은 더 깊다)는 Tick 안이어도 된다
    // (프레임의 파괴 정리 뒤 hook 밖 — hot reload 적용 자리, ScriptRuntime 30장 32.40절).
    const bool frameEnd =
        frameEndHookDepth_ != NoEngineStageDepth && hookDepth_ == frameEndHookDepth_;
    return frameEnd || (!inTick_ && hookDepth_ == 0);
}

Result<uint32> World::RemapRegeneratedHandles(ActorRegenerationRemap remap, void* user) noexcept {
    if (remap == nullptr) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // listener 안에서 다시 부르면 바깥 목록 순회가 깨진다(c5d3-D5).
    if (!RegenerationPlaceAllowed() || remappingHandles_) {
        return Result<uint32>::Failure(ErrorCode::Busy);
    }

    // 값이나 객체를 만들고 끝내지 않는 setter만 쓴다 — 목록을 돌며 바꿔도 장부가 바뀌지 않는다.
    // 재정의 안의 다시 부르기·listener 더하기도 Busy다(함수 전체 — c5d4-D4).
    remappingHandles_ = true;
    ObjectAccessScope scope(Access());
    uint32 changed = 0;
    uint32 unvisited = 0;
    ErrorCode firstError = ErrorCode::None;
    const auto count = [&](const Result<uint32>& visited) noexcept {
        if (visited) {
            changed += visited.Value();
            return;
        }

        if (unvisited++ == 0) {
            firstError = visited.Error();
        }
    };
    for (ActorRecord& record : actors_) {
        changed += RemapReplicatedSubobjects(record, remap, user);
        count(With<Actor>(record.handle, [&](Actor& value) noexcept {
            return value.RemapRegenerationHandles(remap, user);
        }));
        for (const ObjectHandle component : record.components) {
            count(With<Component>(component, [&](Component& value) noexcept {
                return value.RemapRegenerationHandles(remap, user);
            }));
        }
    }

    // 장부의 handle을 빌리지 못하면 장부 불변식 위반이다(조용히 넘기지 않는다 — c5d2-D4).
    if (unvisited != 0) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Regeneration could not visit {Count} objects of World {World} to move their "
                     "native handles; those handles may still point at ended objects ({Error})",
                     unvisited, Name(), ErrorCodeName(firstError));
    }

    // 장부 밖 객체(c5d2-D3). listener 안의 더하기·지우기는 Busy다.
    for (const RegenerationListenerEntry& entry : regenerationListeners_) {
        changed += entry.listener(entry.owner, remap, user);
    }

    changed += RemapEntityLinks(remap, user);
    RemapKeptReferences(remap, user);
    RemapPlacedComponents(remap, user);
    // 새 부모를 얻지 못한 받은 자식은 여기서 보통의 받은 Actor가 된다.
    SeparateHeldChildren();
    // 끝낸 객체 테이블은 이 참조 교체가 끝나면 비운다(32.79절 c6b-D1).
    regenerationEnded_.Clear();
    remappingHandles_ = false;
    // 유효 WorldSettings가 재생성으로 바뀌었으면 끝에 한 번 알린다(Level 레코드 handle은 새 Actor가
    // 자리를 채울 때 바꿨다 — 사이 상태는 알리지 않는다, Docs/Design/WorldSettings 2.5절).
    NotifyWorldSettingsIfChanged();
    return Result<uint32>::Success(changed);
}

bool World::IsEndedForRegeneration(ObjectHandle object) const noexcept {
    if (regenerationEnded_.IsEmpty()) {
        return false;
    }

    // Outer 사슬은 유한하다(패키지에서 끝난다). 회수된 객체는 테이블만 본다.
    ObjectHandle current = object;
    while (!current.IsNull()) {
        if (regenerationEnded_.Contains(current)) {
            return true;
        }

        auto outer = objects_.GetOuter(Access(), current);
        if (!outer) {
            return false;
        }

        current = outer.Value();
    }

    return false;
}

bool World::RecordsRegenerationEnd(ObjectHandle object, bool actor) noexcept {
    // 버리는 새 객체(Constructed — 재생성이 만든 뒤 버린다)는 넣지 않는다. 그 handle을 가리키는
    // 장부 밖 handle은 참조 교체 전에는 없고, 버리기만 하는 묶음은 할당하지 않는다(32.78절
    // c6a4-D1).
    if (actor) {
        return FindActorRecord(object)->state != ActorState::Constructed;
    }

    auto state = ReadComponentState(object);
    return !state || state.Value() != ComponentState::Constructed;
}

Result<void> World::ReserveRegenerationEnded(Span<const ObjectHandle> actors,
                                             Span<const ObjectHandle> components) noexcept {
    usize count = 0;
    for (const ObjectHandle actor : actors) {
        count += RecordsRegenerationEnd(actor, true) ? 1 : 0;
    }

    for (const ObjectHandle component : components) {
        count += RecordsRegenerationEnd(component, false) ? 1 : 0;
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    if (auto reserved = regenerationPlaced_.TryReserve(
            regenerationPlaced_.Size() + CountPlacedForRegeneration(actors, components));
        !reserved) {
        return reserved;
    }

    return regenerationEnded_.Reserve(regenerationEnded_.Count() + count);
}

void World::RecordRegenerationEnded(Span<const ObjectHandle> actors,
                                    Span<const ObjectHandle> components) noexcept {
    // 중복은 AlreadyPresent일 뿐이고 용량은 확보했다.
    for (const ObjectHandle actor : actors) {
        if (RecordsRegenerationEnd(actor, true)) {
            static_cast<void>(regenerationEnded_.Add(actor));
            for (const ObjectHandle component : FindActorRecord(actor)->components) {
                KeepPlacedForRegeneration(component);
            }
        }
    }

    for (const ObjectHandle component : components) {
        if (RecordsRegenerationEnd(component, false)) {
            static_cast<void>(regenerationEnded_.Add(component));
            KeepPlacedForRegeneration(component);
        }
    }
}

Result<void> World::AddRegenerationHandleListener(RegenerationHandleListener listener,
                                                  void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (remappingHandles_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (const RegenerationListenerEntry& entry : regenerationListeners_) {
        if (entry.listener == listener && entry.owner == owner) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return regenerationListeners_.TryPushBack(RegenerationListenerEntry{listener, owner});
}

Result<void> World::RemoveRegenerationHandleListener(RegenerationHandleListener listener,
                                                     void* owner) noexcept {
    if (listener == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (remappingHandles_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize at = 0; at < regenerationListeners_.Size(); ++at) {
        const RegenerationListenerEntry& entry = regenerationListeners_[at];
        if (entry.listener == listener && entry.owner == owner) {
            return regenerationListeners_.TryRemoveAt(at);
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> World::CheckRegenerationEnd(Span<const ObjectHandle> actors,
                                         Span<const ObjectHandle> components) noexcept {
    if (!RegenerationPlaceAllowed()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 먼저 모두 검사한다(하나라도 틀리면 아무것도 바꾸지 않는다).
    for (const ObjectHandle actor : actors) {
        const ActorRecord* entry = FindActorRecord(actor);
        if (entry == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (entry->state == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }
    }

    for (const ObjectHandle component : components) {
        const ComponentRecord* entry = componentRecords_.Find(component.slot);
        if (entry == nullptr || entry->component != component) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        const ActorRecord* owner = FindActorRecord(entry->actor);
        if (owner == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (entry->pendingDestroy || owner->state == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::Destroyed);
        }
    }

    return Result<void>::Success();
}

Result<void> World::PrepareRegenerationSlots(Span<const ObjectHandle> actors) noexcept {
    if (actors.IsEmpty()) {
        return Result<void>::Success();
    }

    // 자리 용량은 자리를 만들 Actor(Constructed가 아닌 것)만큼 먼저 확보한다 — 실패하면 아무것도
    // 바꾸지 않는다(버리기만 하는 묶음은 할당하지 않는다, 32.78절 c6a4-D1).
    usize made = 0;
    for (const ObjectHandle actor : actors) {
        made += FindActorRecord(actor)->state == ActorState::Constructed ? 0 : 1;
    }

    if (!regenerationSlots_.TryEnsureCapacity(regenerationSlots_.Size() + made)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 같은 Entity의 놓지 않은 자리는 앞 묶음이 놓지 않은 것이다(계약 위반 — 크게 알리고 놓는다).
    // 끝내는 Actor가 그 자리를 채운 새 Actor이고 Constructed면 처리기가 그 Actor를 버리는 것이다
    // (기록할 수 없는 Actor라 다시 만들 대상이 아니다 — 32장 32.77절 c6a3-D1): 레코드 삭제가 자리를
    // 채우지 않음으로 되돌리고(UnfillRegenerationSlot — 그 Actor가 목록에서 다시 빠진다) 새 자리는
    // 만들지 않는다. 장부 칸은 새 레코드에 있어 레코드 삭제가 보통처럼 release를 한 번 부른다.
    for (const ObjectHandle actor : actors) {
        const ActorRecord* entry = FindActorRecord(actor);
        // 생성을 끝낸 새 Actor는 버리기가 아니다(32.79절 c6a4 리뷰 should 1 — 그 자리를 그대로 두면
        // 같은 Entity에 열린 자리가 둘이 되어 장부 칸이 엉뚱한 자리에 남는다).
        const bool discarding = entry->state == ActorState::Constructed;
        for (usize index = 0; index < regenerationSlots_.Size(); ++index) {
            RegenerationSlot& stale = regenerationSlots_[index];
            if (stale.released || stale.entity != entry->entityId ||
                (discarding && stale.fresh == actor)) {
                continue;
            }

            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "A regeneration slot of Actor #{Actor} was never released by the previous "
                       "regeneration batch; it is released now before the Actor is ended again",
                       stale.actor.slot);
            ReleaseRegenerationSlotAt(index);
            break;
        }
    }

    // 먼저 모두 담는다(출처 읽기가 실패하면 담은 것을 지우고 장부 칸은 그대로다).
    const usize first = regenerationSlots_.Size();
    for (const ObjectHandle actor : actors) {
        const ActorRecord* entry = FindActorRecord(actor);
        if (entry->state == ActorState::Constructed) {
            continue;
        }

        bool listed = false;
        for (usize index = first; index < regenerationSlots_.Size(); ++index) {
            listed = listed || regenerationSlots_[index].actor == actor;
        }

        if (listed) {
            continue;
        }

        auto origin = objects_.GetOrigin(Access(), actor);
        if (!origin) {
            while (regenerationSlots_.Size() > first) {
                static_cast<void>(regenerationSlots_.TryRemoveAt(regenerationSlots_.Size() - 1));
            }

            return Result<void>::Failure(origin.Error());
        }

        RegenerationSlot slot;
        slot.entity = entry->entityId;
        slot.level = entry->level;
        slot.actor = actor;
        slot.position = OriginalRegenerationPosition(entry->level, entry->levelPosition, first);
        slot.spawnedList = entry->spawnedList;
        slot.transient = entry->transient;
        slot.fromLevel = entry->fromLevel;
        slot.netPlaced = entry->netPlaced;
        slot.prefabIndices = entry->prefabIndices;
        slot.placementAnnounced = entry->placementAnnounced;
        slot.netReceived = entry->netReceived;
#if ROCKS_WITH_EDITOR_DATA
        slot.editorPreview = entry->editorPreview;
#endif
        slot.netReleased = entry->netReleased;
        slot.transformTracking = entry->transformTracking;
        slot.movedByServer = entry->movedByServer;
        slot.origin = origin.Value();
        slot.ledgerEntry = entry->ledgerEntry;
        slot.ledgerInstance = entry->ledgerInstance;
        const LevelRecord* levelEntry = FindLevelRecord(entry->level);
        slot.worldSettings = levelEntry != nullptr && levelEntry->worldSettings == actor;
        slot.levelScript = levelEntry != nullptr && levelEntry->levelScript == actor;
        slot.parentComponent = entry->parentComponent;
        slot.derivedChild = entry->derivedChild;
        slot.childNumber = entry->childNumber;
        slot.receivedChild = entry->receivedChild;
        static_cast<void>(regenerationSlots_.TryPushBack(Move(slot))); // 예약했다
    }

    // 장부 칸을 자리로 옮긴다(레코드 삭제가 release를 부르지 않는다 — 같은 Actor가 이어진다).
    for (usize index = first; index < regenerationSlots_.Size(); ++index) {
        ActorRecord* entry = FindActorRecord(regenerationSlots_[index].actor);
        entry->ledgerEntry = 0;
        entry->ledgerInstance = 0;
    }

    return Result<void>::Success();
}

uint32 World::OriginalRegenerationPosition(ObjectHandle level, uint32 position,
                                           usize count) const noexcept {
    // 앞 묶음의 채우지 않은 자리(끝냈고 아직 만들지 않았거나 잃은 Actor)는 지금 목록에 없다.
    // 테이블의 모든 자리를 같은 기준(테이블을 시작할 때의 목록)으로 두려고 지금 자리를 그 기준으로
    // 바꾼다: 기준 번호 o는 o = position + #(o보다 앞인 빠진 자리)를 만족하는 가장 작은 값이다(빠진
    // 자리마다 뒤를 한 칸씩 민다 — 32.76절 c6a2-D3).
    uint32 original = position;
    for (;;) {
        uint32 missing = 0;
        for (usize index = 0; index < count; ++index) {
            const RegenerationSlot& other = regenerationSlots_[index];
            if (!other.filled && !other.spawnedList && other.level == level &&
                other.position <= original) {
                ++missing;
            }
        }

        if (position + missing == original) {
            return original;
        }

        original = position + missing;
    }
}

void World::UnfillRegenerationSlot(ObjectHandle fresh) noexcept {
    for (RegenerationSlot& slot : regenerationSlots_) {
        if (slot.filled && !slot.released && slot.fresh == fresh) {
            slot.filled = false;
            slot.fresh = ObjectHandle{};
        }
    }
}

void World::KeepReplicationForRegeneration(ActorRecord& record) noexcept {
    // 정리 hook이 끝난 뒤라, 그 안에서 바꾼 것까지 새 Actor가 이어받는다.
    for (RegenerationSlot& slot : regenerationSlots_) {
        const ObjectHandle holder = slot.filled ? slot.fresh : slot.actor;
        if (!slot.released && holder == record.handle) {
            slot.netStopped = record.netStopped;
            slot.netRefused = record.netRefused;
            slot.goneOnClients = record.goneOnClients;
            slot.netSubobjects = Move(record.netSubobjects);
            slot.prefab = Move(record.prefab);
        }
    }
}

bool World::IsActorBeingRegenerated(ObjectHandle actor) const noexcept {
    for (const RegenerationSlot& slot : regenerationSlots_) {
        if (!slot.filled && !slot.released && slot.actor == actor) {
            return !actor.IsNull();
        }
    }

    return false;
}

usize World::FindOpenRegenerationSlot(Guid entity) const noexcept {
    for (usize index = 0; index < regenerationSlots_.Size(); ++index) {
        const RegenerationSlot& slot = regenerationSlots_[index];
        if (!slot.filled && !slot.released && slot.entity == entity) {
            return index;
        }
    }

    return Array<RegenerationSlot>::NotFound;
}

void World::ReleaseRegenerationSlotAt(usize index) noexcept {
    RegenerationSlot& slot = regenerationSlots_[index];
    if (slot.released) {
        return;
    }

    slot.released = true;
    const uint32 ledgerEntry = slot.filled ? 0 : slot.ledgerEntry;
    const uint32 ledgerInstance = slot.ledgerInstance;
    const ObjectHandle actor = slot.actor;
    slot.ledgerEntry = 0;
    slot.ledgerInstance = 0;
    // 모두 놓았으면 테이블을 비운다. 채우지 않고 놓은 자리는 그 Actor가 영구히 빠졌다는 뜻이라
    // 그때까지 다른 자리의 끼울 번호 계산에 빠진 자리로 남는다(32.76절 c6a2-D3).
    bool open = false;
    for (const RegenerationSlot& other : regenerationSlots_) {
        open = open || !other.released;
    }

    if (!open) {
        regenerationSlots_.Clear();
    }

    // 새 Actor를 만들지 못한 자리만 장부에 알린다(Docs/Design/Prefab 12.2.3절 — 레코드 삭제의
    // 통지와 같은 한 번).
    if (ledgerEntry != 0 && ledgerRelease_ != nullptr) {
        ledgerRelease_(actor, ledgerEntry, ledgerInstance, ledgerUser_);
    }

    // 새 WorldSettings를 만들지 못했으면 그 Level은 WorldSettings 없이 남는다(Docs/Design/
    // WorldSettings 2.5절 — 유효 것이 다음 순위로 바뀐 것을 알린다). 채운 자리는 바뀐 것이 있으면
    // 알린다(RemapRegeneratedHandles가 먼저 알렸으면 바뀐 것이 없다).
    NotifyWorldSettingsIfChanged();
}

void World::ReleaseOpenRegenerationSlots() noexcept {
    // 놓을 때 테이블이 비면 Size가 0이 되어 끝난다.
    for (usize index = 0; index < regenerationSlots_.Size(); ++index) {
        if (regenerationSlots_[index].released) {
            continue;
        }

        LogContextScope context("World", Name());
        Log::Error(LogWorld,
                   "The World is shutting down with the regeneration slot of Actor #{Actor} "
                   "still open; the regeneration batch never released it, so it is released now",
                   regenerationSlots_[index].actor.slot);
        ReleaseRegenerationSlotAt(index);
    }

    regenerationSlots_.Clear();
}

void World::ReleaseRegenerationSlot(ObjectHandle oldActor) noexcept {
    for (usize index = 0; index < regenerationSlots_.Size(); ++index) {
        if (regenerationSlots_[index].actor == oldActor && !regenerationSlots_[index].released) {
            ReleaseRegenerationSlotAt(index);
            return;
        }
    }
}

Result<void> World::EndActorsForRegeneration(Span<const ObjectHandle> actors) noexcept {
    if (auto checked = CheckRegenerationEnd(actors, {}); !checked) {
        return checked;
    }

    if (auto reserved = ReserveRegenerationEnded(actors, {}); !reserved) {
        return reserved;
    }

    if (auto prepared = PrepareRegenerationSlots(actors); !prepared) {
        return prepared;
    }

    RecordRegenerationEnded(actors, {});
    return EndActorsNow(actors);
}

Result<void> World::EndComponentsForRegeneration(Span<const ObjectHandle> components) noexcept {
    if (auto checked = CheckRegenerationEnd({}, components); !checked) {
        return checked;
    }

    if (auto reserved = ReserveRegenerationEnded({}, components); !reserved) {
        return reserved;
    }

    RecordRegenerationEnded({}, components);
    return EndComponentsNow(components);
}

Result<void> World::EndForRegeneration(Span<const ObjectHandle> actors,
                                       Span<const ObjectHandle> components) noexcept {
    if (auto checked = CheckRegenerationEnd(actors, components); !checked) {
        return checked;
    }

    if (auto reserved = ReserveRegenerationEnded(actors, components); !reserved) {
        return reserved;
    }

    if (auto prepared = PrepareRegenerationSlots(actors); !prepared) {
        return prepared;
    }

    RecordRegenerationEnded(actors, components);
    // 끝나는 component의 hook이 낸 파괴 요청은 대기일 뿐이다 — 묶음의 Actor는 파괴 대기여도
    // 끝낸다(다시 검사하지 않는다).
    if (auto ended = EndComponentsNow(components); !ended) {
        return ended;
    }

    return EndActorsNow(actors);
}

Result<void> World::EndActorsNow(Span<const ObjectHandle> actors) noexcept {
    // 정리 hook의 활성 전환은 끝에 적용한다(프레임 끝 정리 round와 같다 — 7.4절 ERD104).
    HookScope hooks(*this);
    ChangeWindow window(*this);
    for (const ObjectHandle actor : actors) {
        // 목록의 중복이나 앞 Actor의 hook이 이미 끝낸 Actor는 건너뛴다(hook의 파괴 요청은 대기일 뿐
        // 끝내지 않으므로 중복만 해당한다).
        if (FindActorRecord(actor) == nullptr) {
            continue;
        }

        // 다른 Actor의 붙은 자식은 정리가 월드 자리를 지키며 옮긴다(ERD210).
        // Level의 WorldSettings·레벨 스크립트도 끝낸다(재생성 자리가 새 Actor로 잇는다 — Docs/
        // Design/WorldSettings 2.5절, LevelScript 11.7절 — 레벨 스크립트 간선은 여기서 끊긴다).
        const bool teardown = levelActorTeardown_;
        levelActorTeardown_ = true;
        auto requested = DestroyActorFor(actor, EndPlayReason::Destroyed);
        levelActorTeardown_ = teardown;
        if (!requested) {
            // 용량은 Spawn에서 확보했으므로 실패하지 않는다.
            platform::Fatal("World could not request a regeneration destroy");
        }

        DestroyActorNow(actor);
        const usize queued = destroyActors_.Find(actor);
        if (queued != Array<ObjectHandle>::NotFound) {
            if (auto removed = destroyActors_.TryRemoveAt(queued); !removed) {
                platform::Fatal("World could not drop a regeneration destroy request");
            }
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle>
World::SpawnActorForRegeneration(TypeId type, const ActorRegenerationRecord& record) noexcept {
    // 자식 Actor를 끝내는 동안 hook이 부모를 없앴거나 새 자식을 만들었으면 다시 만들지 않는다.
    // 만들면 부모 없이 남거나 자식이 둘이 된다. 새 자식은 ID도 같으므로 먼저 본다.
    const usize at = FindOpenRegenerationSlot(record.entityGuid);
    // 받은 자식은 부모 없이도 산다.
    if (at != Array<RegenerationSlot>::NotFound && !regenerationSlots_[at].receivedChild &&
        !regenerationSlots_[at].parentComponent.IsNull() &&
        !CanLinkChildActor(regenerationSlots_[at].parentComponent)) {
        return Result<ObjectHandle>::Failure(ErrorCode::Destroyed);
    }

    if (entityIndex_.Contains(record.entityGuid)) {
        return Result<ObjectHandle>::Failure(ErrorCode::AlreadyExists);
    }

    if (at == Array<RegenerationSlot>::NotFound) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 옛 목록·출처로 만들고, 편집 World의 actors면 원래 순서 자리에 끼운다: 끝내기 전 자리에서 같은
    // Level의 아직 채우지 않은 앞 자리(잃었거나 아직 만들지 않은 Actor) 수를 뺀다(c6a-D2).
    const RegenerationSlot& slot = regenerationSlots_[at];
    // WorldSettings 자리는 WorldSettings 파생만 채운다(Level 0번·레코드 handle — Docs/Design/
    // WorldSettings 2.5절).
    if (slot.worldSettings) {
        auto derived = objects_.Types().IsA(type, ObjectTypeIdOf<WorldSettings>());
        if (!derived || !derived.Value()) {
            LogContextScope context("World", Name());
            Log::Error(LogWorld,
                       "Regeneration cannot replace the WorldSettings of a Level with a class "
                       "that does not derive from WorldSettings");
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 레벨 스크립트 자리는 LevelScript 파생만, 아닌 자리는 LevelScript 파생이 아닌 클래스만
    // 채운다(기반을 바꾸면 Level에 둘째가 생기거나 Level이 잃는다 — LevelScript 11.7절).
    if (IsLevelScriptClass(type) != slot.levelScript) {
        LogContextScope context("World", Name());
        if (slot.levelScript) {
            Log::Error(LogWorld,
                       "Regeneration cannot replace the level script of a Level with a class that "
                       "does not derive from LevelScript ({Code})",
                       DiagLevelScriptSpawnRejected);
        } else {
            Log::Error(LogWorld,
                       "Regeneration cannot replace an actor with a class that derives from "
                       "LevelScript ({Code})",
                       DiagLevelScriptSpawnRejected);
        }

        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    ActorPlacement placement;
    placement.spawnedList = slot.spawnedList;
    placement.transient = slot.transient;
    placement.origin = slot.origin;
    placement.insert = Kind() == WorldKind::Editor && !slot.spawnedList;
    if (slot.worldSettings) {
        // 게임 World에서도 0번이다(WorldSettings 자리는 저장 순서와 상관없이 Level 규칙이다).
        placement.insert = true;
        placement.insertAt = 0;
    } else if (placement.insert) {
        uint32 before = 0;
        for (const RegenerationSlot& other : regenerationSlots_) {
            if (!other.filled && !other.spawnedList && other.level == slot.level &&
                other.position < slot.position) {
                ++before;
            }
        }

        placement.insertAt = slot.position - before;
    }

    // transform은 RestoreActorRegeneration이 root에 그대로 되쓴다(Spawn transform은 클래스 root
    // 상대 값과 곱하고 부모가 있으면 월드 값으로 바꿔 계산하므로 쓰지 않는다).
    SpawnParams params;
    params.level = record.level;
    params.entityGuid = record.entityGuid;
#if ROCKS_WITH_EDITOR_DATA
    params.editorPreview = slot.editorPreview;
#endif
    auto spawned = SpawnActorPlaced(type, params, &placement);
    if (!spawned) {
        return spawned;
    }

    // 레벨 스크립트는 선언 subobject에 충돌체가 없어야 하고, 채우면 Level 간선을 새 Actor로 잇는다
    // (LevelScript 11.7절 — 옛 간선은 끝내기가 끊었다).
    if (regenerationSlots_[at].levelScript) {
        auto linked = CheckLevelScriptComponents(spawned.Value());
        if (linked) {
            linked = LinkLevelScript(regenerationSlots_[at].level, spawned.Value());
        }

        if (!linked) {
            (void)DestroyActorFor(spawned.Value(), EndPlayReason::Destroyed);
            return Result<ObjectHandle>::Failure(linked.Error());
        }
    }

    // 장부 칸을 새 레코드로 옮긴다(칸은 늘 한 곳에만 있다).
    RegenerationSlot& filled = regenerationSlots_[at];
    ActorRecord* fresh = FindActorRecord(spawned.Value());
    fresh->ledgerEntry = filled.ledgerEntry;
    fresh->ledgerInstance = filled.ledgerInstance;
    fresh->fromLevel = filled.fromLevel;
    fresh->netReceived = filled.netReceived;
    fresh->netReleased = filled.netReleased;
    fresh->netStopped = filled.netStopped;
    fresh->netRefused = filled.netRefused;
    fresh->goneOnClients = filled.goneOnClients;
    fresh->placementAnnounced = filled.placementAnnounced;
    if (filled.netPlaced) {
        TakePlacedNetActor(*fresh, filled.entity);
    }

    fresh->netSubobjects = Move(filled.netSubobjects);
    fresh->prefabIndices = filled.prefabIndices;
    TakePrefabOrigin(*fresh, Move(filled.prefab));
    filled.ledgerEntry = 0;
    filled.ledgerInstance = 0;
    filled.filled = true;
    filled.fresh = spawned.Value();
    RelinkChildActor(spawned.Value(), filled.parentComponent);
    FindActorRecord(spawned.Value())->derivedChild = filled.derivedChild;
    FindActorRecord(spawned.Value())->childNumber = filled.childNumber;
    FindActorRecord(spawned.Value())->receivedChild = filled.receivedChild;
    if (filled.receivedChild && ParentComponentOf(spawned.Value()).IsNull() &&
        !heldChildren_.TryPushBack(spawned.Value())) {
        SeparateReceivedChild(spawned.Value());
    }

    // 루트를 나중에 정해도 레코드를 보고 따라간다. 새 것의 배치는 처음 보는 것이다.
    (void)TrackActorTransform(spawned.Value(), filled.transformTracking);
    MarkActorMoved(spawned.Value());
    // 새 루트는 받은 배치(용접 포함)를 받은 적이 없다.
    NoteRerooted(spawned.Value());
    if (filled.movedByServer) {
        (void)SetActorMovedByServer(spawned.Value(), true);
    }

    if (filled.worldSettings) {
        if (LevelRecord* level = FindLevelRecord(filled.level); level != nullptr) {
            level->worldSettings = spawned.Value();
        }
    }

    return spawned;
}

Result<void> World::RestoreActorRegeneration(ObjectHandle actor, ActorRegenerationRecord& record,
                                             ActorRegenerationRemap remap, void* user,
                                             ActorRegenerationFieldOutcome* fields) noexcept {
    const ActorRecord* entry = FindActorRecord(actor);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry->state != ActorState::Constructed || remap == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto map = [remap, user](ObjectHandle old) noexcept {
        return old.IsNull() ? old : remap(user, old);
    };

#if ROCKS_WITH_EDITOR_DATA
    // 엔진 필드가 먼저다 — World 기록(owner·켜짐·부착)이 그 뒤에 덮는다(c5b-D3).
    ActorRegenerationFieldOutcome carried;
    RegenerationAssignFields(objects_, Access(), record.fields, remap, user, carried, Name());
    if (fields != nullptr) {
        fields->written += carried.written;
        fields->dropped += carried.dropped + record.unrecordedFields;
        fields->lost += carried.lost;
    }
#else
    static_cast<void>(fields);
#endif

    // 등록하기 전에 이어야 새 컴포넌트가 자식을 따로 만들지 않는다.
    for (const ActorRegenerationRecord::ReceivedChild& received : record.receivedChildren) {
        RelinkReceivedChild(map(received.child), map(received.component));
    }

    const ObjectHandle owner = map(record.owner);
    const ObjectHandle instigator = map(record.instigator);
    auto actorRestored = With<Actor>(actor, [&](Actor& value) noexcept -> Result<ObjectHandle> {
        if (!owner.IsNull()) {
            if (auto set = value.SetOwner(owner); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        if (!instigator.IsNull()) {
            if (auto set = value.SetInstigator(instigator); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

        if (!record.enabled) {
            if (auto set = value.SetEnabled(false); !set) {
                return Result<ObjectHandle>::Failure(set.Error());
            }
        }

#if !ROCKS_WITH_EDITOR_DATA
        // 끝냄·포기 표시와 객체 목록은 자리가 옮긴다. 설정만 기본값으로 돌아가면 서로 어긋난다.
        if (auto set = value.AssignReplication(record.replication); !set) {
            return Result<ObjectHandle>::Failure(set.Error());
        }
#endif

        return Result<ObjectHandle>::Success(value.RootComponent());
    });
    if (!actorRestored) {
        return Result<void>::Failure(actorRestored.Error());
    }

    // 새 root를 옛 root 자리(옮긴 부모·socket·상대 transform·자리)에 둔다. 부모가 없으면 상대 값이
    // 월드 값이다. 옛 root가 새 root가 아닌 객체로 옮으면(실행 중 root — 짝 지은 부분) 그 부분의
    // 되쓰기가 root·자리를 둔다(ScriptRuntime 31장 32.64절 c5c4-D2).
    const ObjectHandle root = actorRestored.Value();
    const ObjectHandle movedRoot = map(record.root);
    // 새 실행 중 root가 SceneComponent가 아니면 그 되쓰기가 root를 두지 않으므로 클래스 root를 옛
    // 자리에 둔다(c5d3-D4).
    const bool rootElsewhere =
        movedRoot != record.root && movedRoot != root &&
        static_cast<bool>(With<SceneComponent>(movedRoot, [](SceneComponent&) noexcept {}));
    if (!root.IsNull() && !record.root.IsNull() && !rootElsewhere) {
        auto placed = RestoreRegenerationAttachment(root, record.parent, record.parentSocket.View(),
                                                    record.rootRelative, record.parentIndex,
                                                    record.lostParent, remap, user);
        if (!placed) {
            return placed;
        }

        // 앵커는 부착 뒤에 둔다(부착이 앵커를 지운다 — c6a-D3).
        if (record.rootAnchored) {
            RestoreRegenerationAnchor(actor, root, record.rootAnchor, record.rootAnchorFrame);
        }
    }

    for (const ActorChildAttachment& attachment : record.children) {
        // 같이 재생성되는 자식은 그 Actor의 기록이 다시 붙인다.
        if (map(attachment.child) != attachment.child) {
            continue;
        }

        auto attached = RestoreRegenerationAttachment(
            attachment.child, attachment.parent, attachment.socket.View(), attachment.relative,
            attachment.index, attachment.lost, remap, user);
        if (attached) {
            continue;
        }

        // 함께 재생성하다 잃은 자식(쌍에 없다 — 옛 객체는 끝났다)은 이 Actor를 잃게 하지 않는다.
        if (!RegenerationChildEnded(attached.Error())) {
            return attached;
        }

        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Component #{Child} that was attached to #{Parent} has ended or is being "
                     "destroyed; regenerated Actor #{Actor} keeps no child there ({Error})",
                     attachment.child.slot, attachment.parent.slot, actor.slot,
                     ErrorCodeName(attached.Error()));
    }

    return Result<void>::Success();
}

Result<void> World::CaptureComponentRegeneration(ObjectHandle component,
                                                 ComponentRegenerationRecord& record) noexcept {
    record.Clear();
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle actor = entry->actor;
    const ActorRecord* owner = FindActorRecord(actor);
    if (owner == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry->pendingDestroy || owner->state == ActorState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    auto fail = [&record](ErrorCode error) noexcept {
        record.Clear();
        return Result<void>::Failure(error);
    };

    ObjectAccessScope scope(Access());
    auto state = ReadComponentState(component);
    if (!state) {
        return fail(state.Error());
    }

    if (state.Value() == ComponentState::PendingDestroy) {
        return fail(ErrorCode::Destroyed);
    }

    // 생성 중(Constructed·미등록)은 기록하지 않는다. 편집 World는 등록까지만 진행해 Constructed로
    // 남으므로 소유 Actor가 등록만 한 상태이고 등록된 component는 기록한다(ScriptRuntime 28장
    // 32.64절 c5c4-D1).
    if (state.Value() == ComponentState::Constructed) {
        auto registered = With<Component>(
            component, [](Component& value) noexcept { return value.IsRegistered(); });
        if (!registered) {
            return fail(registered.Error());
        }

        if (!owner->registeredOnly || !registered.Value()) {
            return fail(ErrorCode::InvalidArgument);
        }
    }

    auto type = objects_.AcquireType(Access(), component);
    if (!type) {
        return fail(type.Error());
    }

    record.component = component;
    record.type = type.Value().Id();
    record.actor = actor;
    record.netReceived = entry->netReceived;
    record.transformTracking = entry->transformTracking;
    if (const ObjectHandle received = ChildActorOf(component); IsReceivedChildActor(received)) {
        record.receivedChild = received;
    }

    // 이름·출처(c6a-D5)와 앵커·frame(c6a-D3)이다.
    if (auto named = objects_.GetName(Access(), component, record.name); !named) {
        return fail(named.Error());
    }

    auto origin = objects_.GetOrigin(Access(), component);
    if (!origin) {
        return fail(origin.Error());
    }

    record.origin = origin.Value();
    if (auto anchor = GetComponentAnchor(component)) {
        auto frame = GetComponentAnchorFrame(component);
        if (!frame) {
            return fail(frame.Error());
        }

        record.anchored = true;
        record.anchor = anchor.Value();
        record.anchorFrame = frame.Value();
    } else if (anchor.Error() != ErrorCode::NotFound) {
        return fail(anchor.Error());
    }

    const usize position = owner->components.Find(component);
    record.position =
        position != Array<ObjectHandle>::NotFound ? position : owner->components.Size();
    auto rooted = With<Actor>(
        actor, [component](Actor& value) noexcept { return value.RootComponent() == component; });
    if (!rooted) {
        return fail(rooted.Error());
    }

    record.root = rooted.Value();
    auto enabled =
        With<Component>(component, [](Component& value) noexcept { return value.IsEnabled(); });
    if (!enabled) {
        return fail(enabled.Error());
    }

    record.enabled = enabled.Value();
    // SceneComponent면 부착 자리와 자식 목록이다. 자식 목록을 먼저 옮겨 두고(빌린 부모를 쥔 채
    // 자식을 빌리지 않는다) 자식마다 socket·상대 값을 읽는다.
    Array<ObjectHandle> children(allocator_);
    auto placed = With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        record.movedByServer = scene.partMovedByServer_;
        record.relative = scene.RelativeTransform();
        record.parent = scene.Parent();
        if (auto socket = record.parentSocket.TryAssign(scene.AttachSocketName()); !socket) {
            return socket;
        }

        for (const ObjectHandle child : scene.Children()) {
            if (auto pushed = children.TryPushBack(child); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    });
    if (!placed && placed.Error() != ErrorCode::TypeMismatch) {
        return fail(placed.Error());
    }

    record.scene = static_cast<bool>(placed);
    if (record.scene && !record.parent.IsNull()) {
        auto index =
            With<SceneComponent>(record.parent, [component](SceneComponent& scene) noexcept {
                return RegenerationChildPosition(scene.Children(), component);
            });
        if (!index) {
            return fail(index.Error());
        }

        record.parentIndex = index.Value();
        if (auto kept = CaptureLostParentPlacement(component, record.parent, record.lostParent);
            !kept) {
            return fail(kept.Error());
        }
    }

    for (usize position = 0; position < children.Size(); ++position) {
        // 이 컴포넌트가 만든 자식 Actor는 새 컴포넌트가 다시 만든다(EngineRuntime 47.4절).
        if (const ObjectHandle child = ChildActorOf(component);
            !child.IsNull() && !IsReceivedChildActor(child) &&
            GetOwningActor(children[position]) == child) {
            continue;
        }

        auto added = record.children.TryEmplaceBack(record.children.GetAllocator());
        if (!added) {
            return fail(added.Error());
        }

        ActorChildAttachment& attachment = *added.Value();
        attachment.child = children[position];
        attachment.parent = component;
        attachment.index = position;
        auto copied =
            With<SceneComponent>(attachment.child, [&attachment](SceneComponent& scene) noexcept {
                attachment.relative = scene.RelativeTransform();
                return attachment.socket.TryAssign(scene.AttachSocketName());
            });
        if (!copied) {
            return fail(copied.Error());
        }
    }

#if ROCKS_WITH_EDITOR_DATA
    if (auto carried = RegenerationCaptureFields(objects_, Access(), component, record.fields,
                                                 record.unrecordedFields, Name());
        !carried) {
        return fail(carried.Error());
    }
#endif

    return Result<void>::Success();
}

Result<void> World::EndComponentsNow(Span<const ObjectHandle> components) noexcept {
    HookScope hooks(*this);
    ChangeWindow window(*this);
    ObjectAccessScope scope(Access());
    for (const ObjectHandle component : components) {
        // 목록의 중복이나 앞 component의 hook이 이미 끝낸 component는 건너뛴다.
        const ComponentRecord* entry = componentRecords_.Find(component.slot);
        if (entry == nullptr || entry->component != component) {
            continue;
        }

        const ObjectHandle actor = entry->actor;
        // 붙은 component는 모두(같은 Actor 것도 — 이 component만 끝난다) 정리가 월드 자리를 지키며
        // 옮긴다(ERD210).
        if (auto requested = MarkComponentDestroy(component); !requested) {
            // 큐 용량은 AddComponent에서 확보했으므로 실패하지 않는다.
            platform::Fatal("World could not request a component regeneration destroy");
        }

        DestroyComponentNow(actor, component, false);
        // 같은 Actor 아래 새 component가 옛 이름을 쓰도록 끝낸 부분 트리의 이름을 놓는다(c6a-D5 —
        // 객체는 회수까지 남는다).
        DiscardOwnedNames(component);
        const usize queued = destroyComponents_.Find(component);
        if (queued != Array<ObjectHandle>::NotFound) {
            if (auto removed = destroyComponents_.TryRemoveAt(queued); !removed) {
                platform::Fatal("World could not drop a component regeneration destroy request");
            }
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle>
World::AddComponentForRegeneration(ObjectHandle actor, TypeId type,
                                   const ComponentRegenerationRecord& record) noexcept {
    auto added = AddComponentAt(actor, type, record.position, false, {}, &record);
    if (!added) {
        return added;
    }

    // Actor를 통째로 다시 만들면 선언 component처럼 복제 상태를 잇지 않는다.
    if (record.actor != actor) {
        return added;
    }

    // 새 것의 배치와 상태는 처음 보는 것이다.
    const ObjectHandle component = added.Value();
    FindComponentRecord(component)->netReceived = record.netReceived;
    (void)TrackComponentTransform(component, record.transformTracking);
    MarkComponentMoved(component);
    if (record.movedByServer) {
        // SceneComponent가 아니게 됐으면 받을 배치가 없다.
        (void)SetComponentMovedByServer(component, true);
        NoteRerooted(actor);
    }

    return added;
}

void World::RestoreRegenerationAnchor(ObjectHandle actor, ObjectHandle component,
                                      const Transform& anchor,
                                      const ComponentAnchorFrame& frame) noexcept {
    if (auto anchored = SetComponentAnchor(component, anchor, frame); !anchored) {
        // 객체는 잃지 않는다 — 추적 인스턴스의 원점만 풀린다.
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "The anchor of regenerated component #{Component} on Actor #{Actor} could "
                     "not be restored; it keeps its relative transform without the instance "
                     "anchor ({Error})",
                     component.slot, actor.slot, ErrorCodeName(anchored.Error()));
    }
}

Result<void> World::RestoreComponentRegeneration(ObjectHandle component,
                                                 ComponentRegenerationRecord& record,
                                                 ActorRegenerationRemap remap, void* user,
                                                 ActorRegenerationFieldOutcome* fields) noexcept {
    const ComponentRecord* entry = componentRecords_.Find(component.slot);
    if (entry == nullptr || entry->component != component) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const ObjectHandle actor = entry->actor;
    ObjectAccessScope scope(Access());
    auto state = ReadComponentState(component);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() != ComponentState::Constructed || remap == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto map = [remap, user](ObjectHandle old) noexcept {
        return old.IsNull() ? old : remap(user, old);
    };

#if ROCKS_WITH_EDITOR_DATA
    // 엔진 필드가 먼저다 — World 기록(켜짐·root·부착)이 그 뒤에 덮는다(c5b-D3와 같다).
    ActorRegenerationFieldOutcome carried;
    RegenerationAssignFields(objects_, Access(), record.fields, remap, user, carried, Name());
    if (fields != nullptr) {
        fields->written += carried.written;
        fields->dropped += carried.dropped + record.unrecordedFields;
        fields->lost += carried.lost;
    }
#else
    static_cast<void>(fields);
#endif

    RelinkReceivedChild(map(record.receivedChild), component);
    if (!record.enabled) {
        auto disabled = With<Component>(
            component, [](Component& value) noexcept { return value.SetEnabled(false); });
        if (!disabled) {
            return disabled;
        }
    }

    const bool scene =
        static_cast<bool>(With<SceneComponent>(component, [](SceneComponent&) noexcept {}));
    if (record.scene && !scene) {
        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Regenerated component #{Component} is no longer a SceneComponent; it is not "
                     "attached where #{Old} was and {Children} attached components stay detached",
                     component.slot, record.component.slot, record.children.Size());
        return Result<void>::Success();
    }

    if (!scene) {
        return Result<void>::Success();
    }

    if (record.root) {
        auto rooted = With<Actor>(actor, [component](Actor& value) noexcept {
            return value.SetRootComponent(component);
        });
        if (!rooted) {
            return rooted;
        }
    }

    // 새 component를 옛 자리(옮긴 부모·socket·상대 transform·자리)에 둔다. 부모가 없으면 상대 값이
    // 월드 값이다.
    if (record.scene) {
        auto placed = RestoreRegenerationAttachment(
            component, record.parent, record.parentSocket.View(), record.relative,
            record.parentIndex, record.lostParent, remap, user);
        if (!placed) {
            return placed;
        }
    }

    for (const ActorChildAttachment& attachment : record.children) {
        // 같이 재생성되는 자식도 새 자식을 이 자리에 붙인다 — 선언 component(클래스 root 등)는
        // 자기 기록이 없어 여기 말고 되쓸 곳이 없다. 자기 기록이 있는 자식은 같은 값을 다시 쓴다
        // (ScriptRuntime 31장 32.64절 c5c4-D3).
        const ObjectHandle child = map(attachment.child);
        auto attached = With<SceneComponent>(child, [&](SceneComponent& value) noexcept {
            return value.RestoreAttachment(component, attachment.socket.View(), attachment.relative,
                                           attachment.index);
        });
        if (attached) {
            continue;
        }

        if (child == attachment.child && !RegenerationChildEnded(attached.Error())) {
            return attached;
        }

        LogContextScope context("World", Name());
        Log::Warning(LogWorld,
                     "Regenerated component #{Child} could not be attached to regenerated "
                     "component #{Parent} where #{Old} was attached; it stays detached ({Error})",
                     child.slot, component.slot, attachment.child.slot,
                     ErrorCodeName(attached.Error()));
    }

    // 앵커는 부착 뒤에 둔다(부착이 앵커를 지운다 — c6a-D3). 새 component가 SceneComponent가
    // 아니면(reload가 기반을 바꿨다) 앵커를 둘 곳이 없다 — 옛 root였으면 Actor 되쓰기가 클래스
    // root에 둔다(32.77절 c6a3-D5).
    const bool anchorable =
        static_cast<bool>(With<SceneComponent>(component, [](SceneComponent&) noexcept {}));
    if (record.anchored && anchorable) {
        RestoreRegenerationAnchor(record.actor, component, record.anchor, record.anchorFrame);
    }

    return Result<void>::Success();
}

Result<void> World::FinishComponentRegeneration(ObjectHandle component) noexcept {
    // 미뤄 추가와 같은 진행이다(Docs/Design/EngineRuntime 17.10절).
    return FinishAddingComponent(component);
}

} // namespace rocks
