#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ComponentDuplicator.h"

#include "ActorLabelText.h"
#include "ChildActorEdits.h"
#include "StructuralEntry.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>

#include <Core/Diagnostics/Log.h>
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

bool ContainsLabel(Span<const String> labels, StringView label) noexcept {
    for (const String& other : labels) {
        if (EqualsIgnoringAsciiCase(other.View(), label)) {
            return true;
        }
    }

    return false;
}

// 끝 숫자 앞의 0을 이름 쪽에 남겨 가른다(UE — Light09 다음은 Light010이다). Actor 이름은 0을 숫자로
// 읽는다.
ActorLabelParts SplitComponentLabel(StringView shown) noexcept {
    ActorLabelParts parts = SplitActorLabel(shown);
    usize end = parts.prefix.ByteCount();
    if (end == shown.ByteCount()) {
        return parts;
    }

    while (end + 1 < shown.ByteCount() && shown.Data()[end] == '0') {
        ++end;
    }

    parts.prefix = StringView(shown.Data(), end);
    return parts;
}

// shown 끝의 숫자를 올려 used에 없는 이름을 짓는다(STD446). 숫자가 없으면 1부터 붙인다.
Result<void> NextComponentLabel(StringView shown, Span<const String> used, String& out) noexcept {
    const ActorLabelParts parts = SplitComponentLabel(shown);
    const bool numbered = parts.prefix.ByteCount() != shown.ByteCount();
    for (uint64 number = numbered ? parts.index + 1 : 1;; ++number) {
        if (auto formatted = FormatActorLabel(parts.prefix, number, out); !formatted) {
            return formatted;
        }

        if (out.ByteCount() > Component::MaxLabelBytes) {
            const usize over = out.ByteCount() - Component::MaxLabelBytes;
            const StringView cut = CutActorLabel(parts.prefix, parts.prefix.ByteCount() - over);
            if (auto formatted = FormatActorLabel(cut, number, out); !formatted) {
                return formatted;
            }
        }

        if (!ContainsLabel(used, out.View())) {
            return Result<void>::Success();
        }
    }
}

} // namespace

ComponentDuplicator::ComponentDuplicator(Allocator& allocator, World& world) noexcept
    : allocator_(allocator), world_(world), sources_(allocator), nodes_(allocator),
      skipped_(allocator), labels_(allocator), names_(allocator), graph_(allocator),
      held_(allocator), copies_(allocator) {
}

Result<void> ComponentDuplicator::Plan(ObjectHandle actor,
                                       Span<const ObjectHandle> components) noexcept {
    actor_ = actor;
    if (auto gathered = GatherSources(components); !gathered) {
        return gathered;
    }

    if (auto ordered = OrderSources(); !ordered) {
        return ordered;
    }

    for (DuplicateComponent& source : sources_) {
        source.firstNode = static_cast<uint32>(nodes_.Size());
        if (auto appended = AppendDuplicateNodes(world_, source.component, nodes_, skipped_);
            !appended) {
            return appended;
        }
    }

    return MakeLabels();
}

Result<void> ComponentDuplicator::GatherSources(Span<const ObjectHandle> components) noexcept {
    if (auto reserved = sources_.TryReserve(components.Size()); !reserved) {
        return reserved;
    }

    auto root =
        world_.With<Actor>(actor_, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    for (usize place = 0; place < components.Size(); ++place) {
        DuplicateComponent source;
        source.component = components[place];
        source.place = static_cast<uint32>(place);
        source.root = components[place] == root.Value();
        auto parent = world_.With<SceneComponent>(
            source.component, [](SceneComponent& value) noexcept { return value.Parent(); });
        if (parent) {
            source.parent = AttachTargetOf(world_, parent.Value());
            source.reparented = !(source.parent == parent.Value());
        } else if (parent.Error() != ErrorCode::TypeMismatch) {
            return Result<void>::Failure(parent.Error());
        }

        (void)sources_.TryPushBack(source); // 예약했다
    }

    return Result<void>::Success();
}

Result<void> ComponentDuplicator::OrderSources() noexcept {
    const auto indexOf = [this](ObjectHandle component) noexcept {
        for (uint32 index = 0; index < sources_.Size(); ++index) {
            if (sources_[index].component == component) {
                return index;
            }
        }

        return NoCopiedParent;
    };

    Array<DuplicateComponent> ordered(allocator_);
    Array<uint32> placed(allocator_);
    Array<uint32> chain(allocator_);
    if (!ordered.TryReserve(sources_.Size()) || !chain.TryReserve(sources_.Size()) ||
        !placed.TryResize(sources_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& at : placed) {
        at = NoCopiedParent;
    }

    for (uint32 start = 0; start < sources_.Size(); ++start) {
        chain.Clear();
        for (uint32 at = start; at != NoCopiedParent && placed[at] == NoCopiedParent;
             at = indexOf(sources_[at].parent)) {
            (void)chain.TryPushBack(at); // 예약했다
        }

        for (usize left = chain.Size(); left > 0; --left) {
            const uint32 at = chain[left - 1];
            DuplicateComponent source = sources_[at];
            const uint32 parent = indexOf(source.parent);
            source.parentSource = parent == NoCopiedParent ? NoCopiedParent : placed[parent];
            placed[at] = static_cast<uint32>(ordered.Size());
            (void)ordered.TryPushBack(source); // 예약했다
        }
    }

    sources_ = Move(ordered);
    return Result<void>::Success();
}

Result<void> ComponentDuplicator::MakeLabels() noexcept {
    auto count = world_.GetComponents(actor_, {});
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    Array<ObjectHandle> components(allocator_);
    if (auto sized = components.TryResize(count.Value()); !sized) {
        return sized;
    }

    if (count = world_.GetComponents(actor_, components.View()); !count) {
        return Result<void>::Failure(count.Error());
    }

    // 있는 이름 뒤에 이번에 지은 이름을 더해 간다.
    Array<String> used(allocator_);
    for (const ObjectHandle component : components) {
        if (world_.IsPendingDestroy(component)) {
            continue;
        }

        String name(allocator_);
        if (auto named = ComponentActions::NameOf(world_, component, name); !named) {
            return named;
        }

        if (auto pushed = used.TryPushBack(Move(name)); !pushed) {
            return pushed;
        }
    }

    // 받은 차례로 짓는다. labels_는 sources_ 차례다.
    if (auto reserved = labels_.TryReserve(sources_.Size()); !reserved) {
        return reserved;
    }

    Array<uint32> byPlace(allocator_);
    if (auto sized = byPlace.TryResize(sources_.Size()); !sized) {
        return sized;
    }

    for (uint32 index = 0; index < sources_.Size(); ++index) {
        byPlace[sources_[index].place] = index;
        (void)labels_.TryPushBack(String(allocator_)); // 예약했다
    }

    String shown(allocator_);
    for (const uint32 index : byPlace) {
        String& label = labels_[index];
        if (auto named = ComponentActions::NameOf(world_, sources_[index].component, shown);
            !named) {
            return named;
        }

        if (auto made = NextComponentLabel(shown.View(), used.View(), label); !made) {
            return made;
        }

        String kept(allocator_);
        if (auto copied = kept.TryAssign(label.View()); !copied) {
            return copied;
        }

        if (auto pushed = used.TryPushBack(Move(kept)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ComponentDuplicator::Create() noexcept {
    // 만드는 동안 스크립트 클래스의 생성 hook이 돌 자리다.
    const ScriptCreationScope creation(world_);
    if (creation.Refusal() != ErrorCode::None) {
        return Result<void>::Failure(creation.Refusal());
    }

    if (auto named = MakeObjectNames(); !named) {
        return named;
    }

    Array<ObjectHandle> roots(allocator_);
    {
        ObjectAccessScope scope(world_.Access());
        if (auto saved =
                SaveDuplicateGraph(world_.Objects(), world_.Access(), nodes_.View(), graph_);
            !saved) {
            return saved;
        }

        if (auto built = Build(roots); !built) {
            return built;
        }
    }

    // 실패하면 사본은 AdoptComponents가 없앴다.
    if (auto adopted = world_.AdoptComponents(actor_, held_.View()); !adopted) {
        return adopted;
    }

    copies_ = Move(roots);
    return Result<void>::Success();
}

Result<void> ComponentDuplicator::MakeObjectNames() noexcept {
    if (auto reserved = names_.TryReserve(sources_.Size()); !reserved) {
        return reserved;
    }

    for (const DuplicateComponent& source : sources_) {
        auto lease = world_.Objects().AcquireType(world_.Access(), source.component);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        String name(allocator_);
        if (auto made = world_.MakeComponentName(actor_, lease.Value().Id(), names_.View(), name);
            !made) {
            return made;
        }

        (void)names_.TryPushBack(Move(name)); // 예약했다
    }

    return Result<void>::Success();
}

Result<void> ComponentDuplicator::Build(Array<ObjectHandle>& roots) noexcept {
    Array<StringView> baseNames(allocator_);
    if (!baseNames.TryReserve(names_.Size()) || !roots.TryReserve(sources_.Size()) ||
        !held_.TryResize(sources_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const String& name : names_) {
        (void)baseNames.TryPushBack(name.View()); // 예약했다
    }

    auto made =
        MakeDuplicateStage(world_.Objects(), world_.Access(), graph_, actor_, baseNames.View());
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
    if (auto created = stage_->CreateObjects(transaction, actor_); !created) {
        return created;
    }

    if (auto applied = stage_->ApplyFields(transaction, graph_.imports.View()); !applied) {
        return applied;
    }

    if (auto checked = stage_->CheckRequired(transaction); !checked) {
        return checked;
    }

    for (const DuplicateComponent& source : sources_) {
        (void)roots.TryPushBack(stage_->Nodes()[source.firstNode]); // 예약했다
    }

    if (auto joined = world_.PrepareComponentCluster(transaction, actor_, roots.View()); !joined) {
        (void)transaction.Fail(joined.Error());
        return joined;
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

Result<void> ComponentDuplicator::Place() noexcept {
    for (usize index = 0; index < sources_.Size(); ++index) {
        if (auto attached = Attach(index); !attached) {
            return attached;
        }
    }

    for (usize index = 0; index < sources_.Size(); ++index) {
        auto labeled = world_.With<Component>(copies_[index], [&](Component& value) noexcept {
            return value.SetLabel(labels_[index].View());
        });
        if (!labeled) {
            return labeled;
        }
    }

    return Result<void>::Success();
}

Result<void> ComponentDuplicator::Attach(usize index) noexcept {
    const DuplicateComponent& source = sources_[index];
    const ObjectHandle copy = copies_[index];
    if (source.root) {
        // 루트의 자리에 겹쳐 둔다. 절대인 값은 부모와 상관없으므로 원래 값을 지킨다.
        return world_.With<SceneComponent>(copy, [&](SceneComponent& value) noexcept {
            Transform relative = value.RelativeTransform();
            const Transform identity;
            if (!value.IsAbsoluteLocation()) {
                relative.translation = identity.translation;
            }

            if (!value.IsAbsoluteRotation()) {
                relative.rotation = identity.rotation;
            }

            if (!value.IsAbsoluteScale()) {
                relative.scale = identity.scale;
            }

            if (auto placed = value.SetRelativeTransform(relative); !placed) {
                return placed;
            }

            return value.AttachTo(source.component, AttachmentRules::KeepRelativeTransform());
        });
    }

    if (source.parent.IsNull()) {
        return Result<void>::Success();
    }

    const ObjectHandle parent =
        source.parentSource == NoCopiedParent ? source.parent : copies_[source.parentSource];
    String socket(allocator_);
    Transform place;
    auto read = world_.With<SceneComponent>(source.component, [&](SceneComponent& value) noexcept {
        place = value.WorldTransformOrComponents();
        return source.reparented ? Result<void>::Success()
                                 : socket.TryAssign(value.AttachSocketName());
    });
    if (!read) {
        return read;
    }

    if (source.reparented) {
        return world_.With<SceneComponent>(copy, [&](SceneComponent& value) noexcept {
            if (auto attached = value.AttachTo(parent, AttachmentRules::KeepRelativeTransform());
                !attached) {
                return attached;
            }

            auto relative = value.TryRelativeTransformForWorld(place);
            return relative ? value.SetRelativeTransform(relative.Value())
                            : Result<void>::Failure(relative.Error());
        });
    }

    return world_.With<SceneComponent>(copy, [&](SceneComponent& value) noexcept {
        return value.AttachTo(parent, AttachmentRules::KeepRelativeTransform(), socket.View());
    });
}

Result<void> ComponentDuplicator::Finish() noexcept {
    // 주인 Actor는 사본이 아니다. 새 Guid만 나눠 받게 소스 없이 더한다.
    ActorDuplicateContext context(allocator_);
    if (auto added = context.TryAdd(actor_, {}, 0); !added) {
        return added;
    }

    for (usize index = 0; index < sources_.Size(); ++index) {
        auto notified = world_.With<Component>(
            copies_[index], [&](Component& value) noexcept { return value.OnDuplicated(context); });
        if (!notified) {
            Log::Warning(LogEditorBackend,
                         "The copy of component #{Slot} could not take new values ({Error}); no "
                         "component is duplicated",
                         sources_[index].component.slot, ErrorCodeName(notified.Error()));
            return notified;
        }
    }

    // 등록 hook이 부른 이벤트가 소스에서처럼 사본에 닿게 먼저 잇는다.
    if (auto bound = stage_->BindEvents(); !bound) {
        return Result<void>::Failure(bound.Error());
    }

    for (usize index = 0; index < sources_.Size(); ++index) {
        if (auto done = world_.FinishAddingComponent(copies_[index]); !done) {
            Log::Warning(LogEditorBackend,
                         "The copy of component #{Slot} could not be registered ({Error}); no "
                         "component is duplicated",
                         sources_[index].component.slot, ErrorCodeName(done.Error()));
            return done;
        }
    }

    return Result<void>::Success();
}

void ComponentDuplicator::WriteCopies(Span<ObjectHandle> out) const noexcept {
    for (usize index = 0; index < copies_.Size(); ++index) {
        out[sources_[index].place] = copies_[index];
    }
}

Result<void> ComponentDuplicator::NoteCopies(TransactionHistory& history) const noexcept {
    return history.NoteCopies(nodes_.View(), stage_->Nodes());
}

Result<void> ComponentDuplicator::CollectAttached(Array<ObjectHandle>& out) noexcept {
    return AppendAttached(world_, copies_.View(), out);
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
