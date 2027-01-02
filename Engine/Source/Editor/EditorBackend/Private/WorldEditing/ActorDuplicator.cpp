#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ActorDuplicator.h"

#include "ActorLabelSet.h"
#include "ActorLabelText.h"
#include "ChildActorEdits.h"
#include "DuplicateInstances.h"
#include "StructuralEntry.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/ActorDuplicateContext.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/ScriptCreationScope.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

namespace rocks::editor::detail {

namespace {

bool RemapFromLess(const EntityRemap& left, const EntityRemap& right) noexcept {
    return GuidLess(left.from, right.from);
}

} // namespace

ActorDuplicator::ActorDuplicator(Allocator& allocator, World& world, DuplicateEntityIds& ids,
                                 const DuplicateInstances& instances) noexcept
    : allocator_(allocator), world_(world), ids_(ids), instances_(instances), levels_(allocator),
      sources_(allocator), nodes_(allocator), nodeSources_(allocator), nodeIndex_(allocator),
      skipped_(allocator), scenes_(allocator), ordered_(allocator), labels_(allocator),
      graph_(allocator), held_(allocator), ownIds_(allocator), table_(allocator),
      copies_(allocator) {
}

Result<void> ActorDuplicator::Plan(Span<const DuplicateEntry> sources,
                                   const Vec3d& offset) noexcept {
    offset_ = offset;
    if (auto sized = copies_.TryResize(sources.Size()); !sized) {
        return sized;
    }

    if (!ordered_.TryReserve(sources.Size()) || !labels_.TryReserve(sources.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const DuplicateEntry& source : sources) {
        (void)ordered_.TryPushBack(source.actor); // 예약했다
        (void)labels_.TryPushBack(String(allocator_));
    }

    if (auto gathered = GatherSources(sources); !gathered) {
        return gathered;
    }

    if (auto gathered = GatherNodes(); !gathered) {
        return gathered;
    }

    return GatherScenes(offset);
}

Result<void> ActorDuplicator::GatherSources(Span<const DuplicateEntry> sources) noexcept {
    if (auto reserved = sources_.TryReserve(sources.Size()); !reserved) {
        return reserved;
    }

    for (usize place = 0; place < sources.Size(); ++place) {
        DuplicateSource source;
        source.actor = sources[place].actor;
        source.place = static_cast<uint32>(place);
        source.root = sources[place].root;
        auto level = world_.GetActorLevel(source.actor);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        usize at = 0;
        while (at < levels_.Size() && !(levels_[at].level == level.Value())) {
            ++at;
        }

        if (at == levels_.Size()) {
            auto instance = world_.GetLevelInstanceGuid(level.Value());
            if (!instance) {
                return Result<void>::Failure(instance.Error());
            }

            DuplicateLevel made;
            made.level = level.Value();
            made.instance = instance.Value();
            if (auto pushed = levels_.TryPushBack(made); !pushed) {
                return pushed;
            }
        }

        source.level = static_cast<uint32>(at);
        ++levels_[at].sourceCount;
        source.worldId = world_.GetEntityId(source.actor);
        auto local = world_.With<Actor>(
            source.actor, [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
        if (!local) {
            return Result<void>::Failure(local.Error());
        }

        source.localId = local.Value();
        auto fresh = TryNewGuid();
        if (!fresh) {
            return Result<void>::Failure(fresh.Error());
        }

        source.newId = fresh.Value();
        if (auto added = ids_.Add(level.Value(), levels_[at].instance, source.localId, source.newId,
                                  source.worldId);
            !added) {
            return added;
        }

        (void)sources_.TryPushBack(source); // 예약했다
    }

    // Level마다 따로 넣으므로 Level끼리 모은다. 한 Level 안에서는 받은 차례다.
    algo::Sort(
        sources_.View(), [](const DuplicateSource& left, const DuplicateSource& right) noexcept {
            return left.level != right.level ? left.level < right.level : left.place < right.place;
        });
    uint32 first = 0;
    for (DuplicateLevel& level : levels_) {
        level.firstSource = first;
        first += level.sourceCount;
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::GatherNodes() noexcept {
    for (usize index = 0; index < sources_.Size(); ++index) {
        DuplicateSource& source = sources_[index];
        source.firstNode = static_cast<uint32>(nodes_.Size());
        if (auto appended = AppendDuplicateNodes(world_, source.actor, nodes_, skipped_);
            !appended) {
            return appended;
        }

        for (uint32 node = source.firstNode; node < nodes_.Size(); ++node) {
            if (auto added = nodeIndex_.Insert(nodes_[node], node); !added) {
                return Result<void>::Failure(added.Error());
            }

            if (auto pushed = nodeSources_.TryPushBack(static_cast<uint32>(index)); !pushed) {
                return pushed;
            }
        }

        source.nodeCount = static_cast<uint32>(nodes_.Size()) - source.firstNode;
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::GatherScenes(const Vec3d& offset) noexcept {
    const bool moving = !(offset == Vec3d::Zero());
    for (usize index = 0; index < sources_.Size(); ++index) {
        DuplicateSource& source = sources_[index];
        auto root = world_.With<Actor>(source.actor,
                                       [](Actor& actor) noexcept { return actor.RootComponent(); });
        if (!root) {
            return Result<void>::Failure(root.Error());
        }

        for (uint32 node = source.firstNode; node < source.firstNode + source.nodeCount; ++node) {
            DuplicateScene scene;
            scene.node = node;
            auto read =
                world_.With<SceneComponent>(nodes_[node], [&](SceneComponent& value) noexcept {
                    scene.parent = value.Parent();
                    scene.absolute = value.IsAbsoluteLocation();
                });
            if (!read) {
                // SceneComponent가 아닌 노드다.
                if (read.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return read;
            }

            // 복제하지 않는 부모는 건너뛰고 그 위의 부모에 붙인다. 자식 Actor 안이면 그것을 만든
            // 컴포넌트다(편집이 붙이는 자리와 같다, EngineRuntime 47.8절).
            while (!scene.parent.IsNull()) {
                if (const ObjectHandle mount = AttachTargetOf(world_, scene.parent);
                    !(mount == scene.parent)) {
                    scene.parent = mount;
                    scene.reparented = true;
                }

                if (!skipped_.Contains(scene.parent) &&
                    (!instances_.Contains(scene.parent) || instances_.HasCopy(scene.parent))) {
                    break;
                }

                auto above = world_.With<SceneComponent>(
                    scene.parent, [](SceneComponent& value) noexcept { return value.Parent(); });
                if (!above) {
                    return Result<void>::Failure(above.Error());
                }

                scene.parent = above.Value();
                scene.reparented = true;
            }

            if (const uint32* parent = nodeIndex_.Find(scene.parent); parent != nullptr) {
                scene.parentNode = *parent;
            } else {
                scene.underInstance = instances_.HasCopy(scene.parent);
            }

            const bool parentCopied = scene.parentNode != NotCopied || scene.underInstance;

            if (nodes_[node] == root.Value()) {
                source.parentSource =
                    scene.parentNode == NotCopied ? NotCopied : nodeSources_[scene.parentNode];
                scene.moves = moving && (!parentCopied || scene.absolute);
            } else if (root.Value().IsNull() && !parentCopied) {
                // 루트를 정하지 않은 Actor는 Actor 안에 부모가 없는 것이 모두 자리를 정한다.
                scene.moves = moving;
            }

            if (auto planned = PlanPlace(scene, offset); !planned) {
                return planned;
            }

            if (auto pushed = scenes_.TryPushBack(scene); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::PlanPlace(DuplicateScene& scene, const Vec3d& offset) noexcept {
    if (scene.reparented) {
        ObjectHandle above{};
        auto read =
            world_.With<SceneComponent>(nodes_[scene.node], [&](SceneComponent& value) noexcept {
                scene.world = value.WorldTransformOrComponents();
                above = value.Parent();
            });
        while (read && !above.IsNull()) {
            ++scene.depth;
            read = world_.With<SceneComponent>(
                above, [&above](SceneComponent& value) noexcept { above = value.Parent(); });
        }

        return read;
    }

    if (!scene.moves) {
        return Result<void>::Success();
    }

    auto moved =
        world_.With<SceneComponent>(nodes_[scene.node], [&](SceneComponent& value) noexcept {
            return value.TryRelativeTransformForWorld(value.WorldLocation() + offset,
                                                      value.WorldQuaternion());
        });
    if (!moved) {
        Log::Warning(LogEditorBackend,
                     "The copy of actor #{Slot} cannot be moved: the parent it is attached to has "
                     "no invertible transform ({Error})",
                     sources_[nodeSources_[scene.node]].actor.slot, ErrorCodeName(moved.Error()));
        return Result<void>::Failure(moved.Error());
    }

    scene.relativeLocation = moved.Value().translation;
    return Result<void>::Success();
}

Result<void> ActorDuplicator::MakeLabel(usize place, ActorLabelSet& labels) noexcept {
    String& label = labels_[place];
    return VisitShownActorLabel(world_, ordered_[place], [&](StringView name) noexcept {
        return labels.MakeUnique(name, label);
    });
}

Result<void> ActorDuplicator::Create() noexcept {
    // 만드는 동안 스크립트 클래스의 생성 hook이 돌 자리다.
    const ScriptCreationScope creation(world_);
    if (creation.Refusal() != ErrorCode::None) {
        return Result<void>::Failure(creation.Refusal());
    }

    {
        ObjectAccessScope scope(world_.Access());
        if (auto saved =
                SaveDuplicateGraph(world_.Objects(), world_.Access(), nodes_.View(), graph_);
            !saved) {
            return saved;
        }

        RedirectImports();
        if (auto built = Build(); !built) {
            return built;
        }
    }

    return Adopt();
}

void ActorDuplicator::RedirectImports() noexcept {
    for (ObjectHandle& target : graph_.imports) {
        if (instances_.Contains(target)) {
            target = instances_.FindCopy(target);
            continue;
        }

        // 자식 Actor는 저장하지 않아 짝이 없다. 함께 복제한 컴포넌트가 만든 것을 사본이 가리키면
        // 소스의 자식에 매이므로 비운다.
        const ObjectHandle mount = AttachTargetOf(world_, target);
        if (!(mount == target) && (nodeIndex_.Contains(mount) || skipped_.Contains(mount) ||
                                   instances_.Contains(mount))) {
            target = ObjectHandle{};
        }
    }
}

Result<void> ActorDuplicator::Build() noexcept {
    auto made = MakeDuplicateStage(world_.Objects(), world_.Access(), graph_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    stage_ = Move(made.Value());
    auto permit = world_.BeginExternalCreation();
    if (!permit) {
        return Result<void>::Failure(permit.Error());
    }

    auto context = permit.Value().CreateContext(allocator_);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    ConstructionContext& transaction = *context.Value();
    if (auto created = stage_->CreateObjects(transaction); !created) {
        return created;
    }

    if (auto applied = stage_->ApplyFields(transaction, graph_.imports.View()); !applied) {
        return applied;
    }

    if (auto checked = stage_->CheckRequired(transaction); !checked) {
        return checked;
    }

    for (uint32 index = 0; index < levels_.Size(); ++index) {
        const DuplicateLevel& level = levels_[index];
        auto ready = RemapEntityIds(transaction, index);
        if (ready) {
            ready = world_.PrepareActorCluster(transaction, level.level,
                                               CopyNodes(level.firstSource, level.sourceCount));
        }

        if (!ready) {
            (void)transaction.Fail(ready.Error());
            return ready;
        }
    }

    Array<ObjectHandle> roots(allocator_);
    Result<void> room = roots.TryReserve(sources_.Size());
    if (room) {
        room = held_.TryResize(sources_.Size());
    }

    if (!room) {
        (void)transaction.Fail(room.Error());
        return room;
    }

    for (const DuplicateSource& source : sources_) {
        (void)roots.TryPushBack(stage_->Nodes()[source.firstNode]); // 예약했다
    }

    if (auto committed = transaction.Commit(roots.View(), held_.View()); !committed) {
        return committed;
    }

    if (auto copied = CopyDuplicateNativeData(allocator_, world_.Objects(), world_.Access(),
                                              nodes_.View(), stage_->Nodes());
        !copied) {
        world_.DiscardUnadopted(held_.View());
        return copied;
    }

    return Result<void>::Success();
}

Span<const ObjectHandle> ActorDuplicator::CopyNodes(uint32 firstSource,
                                                    uint32 sourceCount) const noexcept {
    const DuplicateSource& first = sources_[firstSource];
    const DuplicateSource& last = sources_[firstSource + sourceCount - 1];
    return stage_->Nodes().Slice(first.firstNode,
                                 last.firstNode + last.nodeCount - first.firstNode);
}

Result<Guid> ActorDuplicator::IssueEntityId(void* user, Guid old) noexcept {
    const auto& self = *static_cast<const ActorDuplicator*>(user);
    const EntityRemap* own = FindEntityRemap(self.ownIds_.View(), old);
    return own != nullptr ? Result<Guid>::Success(own->to)
                          : Result<Guid>::Failure(ErrorCode::NotFound);
}

Result<void> ActorDuplicator::AddWorldIds(void* user, Array<EntityRemap>& out) noexcept {
    const auto& self = *static_cast<const ActorDuplicator*>(user);
    for (const EntityRemap& entry : self.table_) {
        // 사본 자신의 Guid는 이미 들어 있다.
        if (FindEntityRemap(self.ownIds_.View(), entry.from) != nullptr) {
            continue;
        }

        if (auto pushed = out.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::RemapEntityIds(ConstructionContext& transaction,
                                             uint32 level) noexcept {
    const DuplicateLevel& owner = levels_[level];
    ownIds_.Clear();
    for (uint32 index = 0; index < owner.sourceCount; ++index) {
        const DuplicateSource& source = sources_[owner.firstSource + index];
        if (source.localId == Guid{}) {
            continue;
        }

        if (auto pushed = ownIds_.TryPushBack(EntityRemap{source.localId, source.newId}); !pushed) {
            return pushed;
        }
    }

    algo::Sort(ownIds_.View(), &RemapFromLess);
    if (auto made = ids_.MakeTable(owner.level, table_); !made) {
        return made;
    }

    EntityRemapCallbacks callbacks;
    callbacks.issue = &IssueEntityId;
    callbacks.deriveExpanded = &AddWorldIds;
    callbacks.user = this;
    Array<EntityRemap> issued(allocator_);
    return RemapStagedEntities(transaction, world_.Objects().Types(),
                               CopyNodes(owner.firstSource, owner.sourceCount), callbacks, issued);
}

Result<void> ActorDuplicator::Adopt() noexcept {
    Array<Guid> ids(allocator_);
    if (auto reserved = ids.TryReserve(sources_.Size()); !reserved) {
        world_.DiscardUnadopted(held_.View());
        return reserved;
    }

    for (const DuplicateSource& source : sources_) {
        (void)ids.TryPushBack(source.newId); // 예약했다
    }

    for (const DuplicateLevel& level : levels_) {
        // 한 Level의 사본끼리는 서로 붙을 수 있으므로 구간 하나다.
        ActorAdoptGroup group;
        group.actorCount = level.sourceCount;
        ActorAdoptOptions options;
        options.level = level.level;
        options.list = ActorAdoptList::Placed;
        options.entityIds = ids.View().Slice(level.firstSource, level.sourceCount);
        options.groups = Span<const ActorAdoptGroup>(&group, 1);
        options.deferred = true;
        auto adopted =
            world_.AdoptActors(held_.View().Slice(level.firstSource, level.sourceCount), options);
        if (!adopted) {
            // 이 Level의 것은 AdoptActors가 없앴다. 뒤 Level의 것만 남았다.
            const usize next = level.firstSource + level.sourceCount;
            world_.DiscardUnadopted(held_.View().Slice(next, held_.Size() - next));
            return Result<void>::Failure(adopted.Error());
        }

        for (uint32 index = 0; index < level.sourceCount; ++index) {
            const DuplicateSource& source = sources_[level.firstSource + index];
            copies_[source.place] = stage_->Nodes()[source.firstNode];
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::Place() noexcept {
    for (const DuplicateScene& scene : scenes_) {
        if (auto attached = Attach(scene); !attached) {
            return attached;
        }
    }

    if (auto kept = KeepWorldPlaces(); !kept) {
        return kept;
    }

    for (const DuplicateScene& scene : scenes_) {
        if (!scene.moves) {
            continue;
        }

        if (auto moved = MoveRoot(scene); !moved) {
            return moved;
        }
    }

    for (usize place = 0; place < copies_.Size(); ++place) {
        auto labeled = world_.With<Actor>(copies_[place], [&](Actor& actor) noexcept {
            return actor.SetLabel(labels_[place].View());
        });
        if (!labeled) {
            return labeled;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::Attach(const DuplicateScene& scene) noexcept {
    const ObjectHandle copy = stage_->Nodes()[scene.node];
    ObjectHandle parent = scene.parent;
    if (scene.parentNode != NotCopied) {
        parent = stage_->Nodes()[scene.parentNode];
    } else if (scene.underInstance) {
        parent = instances_.FindCopy(scene.parent);
        if (parent.IsNull()) {
            Log::Warning(LogEditorBackend,
                         "The copy of actor #{Slot} cannot be attached: component #{Parent} of the "
                         "copied prefab instance has no copy",
                         sources_[nodeSources_[scene.node]].actor.slot, scene.parent.slot);
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    auto current = world_.With<SceneComponent>(
        copy, [](SceneComponent& value) noexcept { return value.Parent(); });
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    if (parent.IsNull() || current.Value() == parent) {
        return Result<void>::Success();
    }

    // 건너뛴 부모의 socket은 새 부모에 뜻이 없다.
    String socket(allocator_);
    if (!scene.reparented) {
        auto read =
            world_.With<SceneComponent>(nodes_[scene.node], [&](SceneComponent& value) noexcept {
                return socket.TryAssign(value.AttachSocketName());
            });
        if (!read) {
            return read;
        }
    }

    return world_.With<SceneComponent>(copy, [&](SceneComponent& value) noexcept {
        return value.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), socket.View());
    });
}

bool ActorDuplicator::IsCarried(const DuplicateScene& scene,
                                Span<const uint32> scenes) const noexcept {
    const DuplicateScene* at = &scene;
    while (!at->absolute && !at->underInstance && at->parentNode != NotCopied) {
        at = &scenes_[scenes[at->parentNode]];
    }

    return !at->absolute && at->underInstance;
}

Result<void> ActorDuplicator::KeepWorldPlaces() noexcept {
    Array<const DuplicateScene*> kept(allocator_);
    Array<uint32> scenes(allocator_);
    for (const DuplicateScene& scene : scenes_) {
        if (!scene.reparented) {
            continue;
        }

        if (auto pushed = kept.TryPushBack(&scene); !pushed) {
            return pushed;
        }
    }

    if (kept.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto sized = scenes.TryResize(nodes_.Size()); !sized) {
        return sized;
    }

    for (usize index = 0; index < scenes_.Size(); ++index) {
        scenes[scenes_[index].node] = static_cast<uint32>(index);
    }

    // 부모의 자리가 먼저 맞아야 자식의 상대 값을 셀 수 있다.
    algo::Sort(kept.View(), [](const DuplicateScene* left, const DuplicateScene* right) noexcept {
        return left->depth != right->depth ? left->depth < right->depth : left->node < right->node;
    });
    for (const DuplicateScene* scene : kept) {
        const ObjectHandle copy = stage_->Nodes()[scene->node];
        Transform place = scene->world;
        // 인스턴스의 사본은 이미 옮긴 자리에 있다. 보통 사본의 루트는 이 뒤에 옮긴다.
        if (IsCarried(*scene, scenes.View())) {
            place.translation = place.translation + offset_;
        }

        auto placed = world_.With<SceneComponent>(copy, [&](SceneComponent& value) noexcept {
            auto relative = value.TryRelativeTransformForWorld(place);
            return relative ? value.SetRelativeTransform(relative.Value())
                            : Result<void>::Failure(relative.Error());
        });
        if (!placed) {
            Log::Warning(LogEditorBackend,
                         "Component #{Slot} was attached to a component that is not saved, and its "
                         "place cannot be kept under the next parent ({Error})",
                         nodes_[scene->node].slot, ErrorCodeName(placed.Error()));
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::MoveRoot(const DuplicateScene& scene) noexcept {
    return world_.With<SceneComponent>(
        stage_->Nodes()[scene.node], [&](SceneComponent& value) noexcept {
            if (!scene.reparented) {
                return value.SetRelativeLocation(scene.relativeLocation);
            }

            // 새 부모 아래의 자리는 붙인 뒤에야 셀 수 있다.
            auto relative = value.TryRelativeTransformForWorld(value.WorldLocation() + offset_,
                                                               value.WorldQuaternion());
            return relative ? value.SetRelativeLocation(relative.Value().translation)
                            : Result<void>::Failure(relative.Error());
        });
}

Result<void> ActorDuplicator::NotifyDuplicated() noexcept {
    const Span<const ObjectHandle> made = stage_->Nodes();
    ActorDuplicateContext context(allocator_);
    for (const DuplicateSource& source : sources_) {
        if (auto added = context.TryAdd(made[source.firstNode], source.actor, source.root);
            !added) {
            return added;
        }
    }

    for (const DuplicateSource& source : sources_) {
        for (uint32 node = source.firstNode; node < source.firstNode + source.nodeCount; ++node) {
            const auto notify = [&context](auto& target) noexcept {
                return target.OnDuplicated(context);
            };
            auto notified = node == source.firstNode ? world_.With<Actor>(made[node], notify)
                                                     : world_.With<Component>(made[node], notify);
            if (notified) {
                continue;
            }

            // component도 Actor도 아닌 하위 객체다. hook이 돌려준 같은 오류와 헷갈리지 않게 형을
            // 본다.
            if (node != source.firstNode && notified.Error() == ErrorCode::TypeMismatch &&
                !world_.With<Component>(made[node], [](Component&) noexcept {})) {
                continue;
            }

            Log::Warning(LogEditorBackend,
                         "The copy of actor #{Slot} could not take new values ({Error}); no actor "
                         "is duplicated",
                         source.actor.slot, ErrorCodeName(notified.Error()));
            return notified;
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::Finish() noexcept {
    if (auto notified = NotifyDuplicated(); !notified) {
        return notified;
    }

    // 등록 hook이 부른 이벤트가 소스에서처럼 사본에 닿게 먼저 잇는다.
    if (auto bound = stage_->BindEvents(); !bound) {
        return Result<void>::Failure(bound.Error());
    }

    // 부모 Actor의 등록이 먼저 끝나야 자식의 등록 hook이 끝난 부모를 본다.
    Array<uint8> finished(allocator_);
    Array<uint32> chain(allocator_);
    if (auto sized = finished.TryResize(sources_.Size()); !sized) {
        return sized;
    }

    for (uint8& mark : finished) {
        mark = 0;
    }

    for (uint32 start = 0; start < sources_.Size(); ++start) {
        chain.Clear();
        uint32 at = start;
        while (at != NotCopied && finished[at] == 0) {
            finished[at] = 1;
            if (auto pushed = chain.TryPushBack(at); !pushed) {
                return pushed;
            }

            at = sources_[at].parentSource;
        }

        for (usize left = chain.Size(); left > 0; --left) {
            const ObjectHandle copy = copies_[sources_[chain[left - 1]].place];
            if (auto done = world_.FinishSpawning(copy); !done) {
                Log::Warning(LogEditorBackend,
                             "The copy of actor #{Slot} could not be registered ({Error}); no "
                             "actor is duplicated",
                             sources_[chain[left - 1]].actor.slot, ErrorCodeName(done.Error()));
                return done;
            }
        }
    }

    return CheckRegistered();
}

Result<void> ActorDuplicator::CheckRegistered() const noexcept {
    const Span<const ObjectHandle> made = stage_->Nodes();
    for (usize node = 0; node < made.Size(); ++node) {
        if (world_.DidComponentFail(made[node])) {
            Log::Warning(LogEditorBackend,
                         "The copy of component #{Slot} could not be registered; no actor is "
                         "duplicated",
                         nodes_[node].slot);
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    return Result<void>::Success();
}

Result<void> ActorDuplicator::NoteCopies(TransactionHistory& history) const noexcept {
    return history.NoteCopies(nodes_.View(), stage_->Nodes());
}

Result<void> ActorDuplicator::CollectAttached(Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> children(allocator_);
    for (const DuplicateScene& scene : scenes_) {
        const bool inside = scene.parentNode != NotCopied
                                ? nodeSources_[scene.parentNode] == nodeSources_[scene.node]
                                : scene.parent.IsNull();
        if (inside) {
            continue;
        }

        if (auto pushed = children.TryPushBack(stage_->Nodes()[scene.node]); !pushed) {
            return pushed;
        }
    }

    return AppendAttached(world_, children.View(), out);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
