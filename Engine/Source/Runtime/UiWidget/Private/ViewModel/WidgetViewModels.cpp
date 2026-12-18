#include "ViewModelInstanceSetup.h"
#include "ViewModelSourcePreparation.h"
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>
#include <UiWidget/Binding/WidgetModelConnections.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/ViewModel/ViewModelCollection.h>
#include <UiWidget/ViewModel/ViewModelCollection.generated.h>
#include <UiWidget/ViewModel/ViewModelResolver.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <Object/PropertyPath.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetViewModels{"UiWidget.ViewModel"};

// 대상 객체가 이미 사라졌다는 오류인지다(구독·등록을 풀 때 조용히 넘어가도 되는 경우).
bool ViewModelObjectGone(ErrorCode error) noexcept {
    return error == ErrorCode::StaleHandle || error == ErrorCode::Destroyed;
}

// 구독으로 실행되는 결합 한쪽이다. 실행 중에 같은 쪽이 다시 들어오면 건너뛴다(53.5.2절 7항).
struct ViewModelBindingGuard {
    WidgetFieldBindings::Setter setter;
    Guid binding;
    bool running = false;
};

// setter를 재귀 막기로 감싼다(UE View/MVVMView.cpp 816–828행 — Warning 후 건너뛰고, 건너뛴 실행은
// 실패가 아니다).
Result<WidgetFieldBindings::Setter>
GuardViewModelBinding(Allocator& allocator, Guid binding,
                      WidgetFieldBindings::Setter setter) noexcept {
    auto made = SharedPtr<ViewModelBindingGuard>::TryMake(allocator);
    if (!made) {
        return Result<WidgetFieldBindings::Setter>::Failure(made.Error());
    }

    made.Value()->setter = Move(setter);
    made.Value()->binding = binding;
    return Result<WidgetFieldBindings::Setter>::Success(WidgetFieldBindings::Setter::CreateLambda(
        [guard = made.Value()](ObjectRegistry& objects, ObjectHandle target,
                               const FieldValue& value) noexcept -> Result<void> {
            if (guard->running) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} was skipped because it is already "
                             "running (recursive view model binding)",
                             guard->binding);
                return Result<void>::Success();
            }

            guard->running = true;
            ROCKS_ON_SCOPE_EXIT {
                guard->running = false;
            };
            return guard->setter.Execute(objects, target, value);
        }));
}

} // namespace

Result<ObjectHandle> ViewModelInstanceSetup::Create(ConstructionContext& stage, ObjectHandle owner,
                                                    const SharedPtr<const ViewModelViewData>& view,
                                                    Span<const ObjectHandle> nodes) noexcept {
    auto made =
        stage.Create<WidgetViewModels>(GeneratedType<WidgetViewModels>::Id(), owner, "ViewModels");
    if (!made) {
        return made;
    }

    auto models = stage.GetForWrite<WidgetViewModels>(made.Value());
    if (!models) {
        return Result<ObjectHandle>::Failure(models.Error());
    }

    WidgetViewModels& instance = *models.Value();
    const usize definitions = view->definitions.Size();
    Array<ObjectHandle> empty(stage.ObjectAllocator());
    Result<void> prepared = empty.TryResize(definitions);
    if (prepared) {
        prepared = stage.AssignReferences(made.Value(), instance.sources_, empty.View());
    }

    if (prepared) {
        prepared = stage.AssignReferences(made.Value(), instance.resolvers_, empty.View());
    }

    if (prepared) {
        prepared = instance.nodes_.TryEnsureCapacity(view->nodes.Size());
    }

    for (usize slot = 0; prepared && slot < view->nodes.Size(); ++slot) {
        const usize node = view->nodes[slot];
        if (node >= nodes.Size()) {
            return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
        }

        prepared = instance.nodes_.TryPushBack(nodes[node]);
    }

    if (prepared) {
        prepared = instance.manual_.TryResize(definitions);
    }

    if (prepared) {
        prepared = instance.resolved_.TryResize(definitions);
    }

    if (prepared) {
        prepared = instance.contextParents_.TryResize(definitions);
    }

    if (prepared) {
        prepared = instance.contextIndices_.TryResize(definitions);
    }

    if (prepared) {
        prepared = instance.warned_.TryResize(view->bindings.Size());
    }

    if (!prepared) {
        return Result<ObjectHandle>::Failure(prepared.Error());
    }

    instance.view_ = view;
    instance.owner_ = owner;
    return made;
}

WidgetViewModels::WidgetViewModels(Allocator& allocator) noexcept
    : UserWidgetExtension(allocator), sources_(allocator), resolvers_(allocator), nodes_(allocator),
      manual_(allocator), resolved_(allocator), warned_(allocator), contextParents_(allocator),
      contextIndices_(allocator), contextChildren_(allocator) {
}

Result<void> WidgetViewModels::SetViewModel(ObjectRegistry& objects, StringView name,
                                            ObjectHandle model) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        const auto& definition = view_->definitions[index];
        if (definition.name.View() != name) {
            continue;
        }

        if (!definition.settable) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!model.IsNull()) {
            auto type = objects.AcquireType(objects.OwnerAccess(), model);
            if (!type) {
                return Result<void>::Failure(type.Error());
            }

            if (!type.Value().IsA(definition.type)) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        }

        return SetSource(objects, index, model, !model.IsNull());
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> WidgetViewModels::SetViewModelByType(ObjectRegistry& objects,
                                                  ObjectHandle model) noexcept {
    if (!view_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto type = objects.AcquireType(objects.OwnerAccess(), model);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    usize found = IndexNone;
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        if (!type.Value().IsA(view_->definitions[index].type)) {
            continue;
        }

        if (found != IndexNone) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        found = index;
    }

    if (found == IndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!view_->definitions[found].settable) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return SetSource(objects, found, model, true);
}

Result<ObjectHandle> WidgetViewModels::ViewModel(StringView name) const noexcept {
    if (view_) {
        for (usize index = 0; index < view_->definitions.Size(); ++index) {
            if (view_->definitions[index].name.View() == name) {
                return Result<ObjectHandle>::Success(sources_.View()[index]);
            }
        }
    }

    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
}

usize WidgetViewModels::ActiveBindingCount() const noexcept {
    return connections_ ? connections_->BindingCount() : 0;
}

usize WidgetViewModels::ContextChildCount() const noexcept {
    return contextChildren_.Size();
}

void WidgetViewModels::OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept {
    if (!view_) {
        return;
    }

    owner_ = owner.Handle();
    // 전역 모음을 먼저 정한다(GlobalCollection 준비가 쓴다).
    SubscribeCollection(objects);
    const auto access = objects.OwnerAccess();
    // 수동으로 설정한 소스는 그대로 두고 나머지를 생성 방식대로 준비한다(UE
    // UMVVMView::InitializeSource).
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        if (manual_[index]) {
            continue;
        }

        const ObjectHandle source = ViewModelSourcePreparation::Prepare(objects, *this, index);
        if (source.IsNull()) {
            continue;
        }

        if (auto stored = objects.SetReferenceAt(access, Handle(), sources_, index, source);
            !stored) {
            Log::Warning(LogWidgetViewModels,
                         "The view model '{Name}' could not be stored ({Error}); its bindings do "
                         "not run",
                         view_->definitions[index].name.View(), ErrorCodeName(stored.Error()));
            if (resolved_[index]) {
                resolved_[index] = false;
                ReleaseResolved(objects, index, source);
            }
        }
    }

    constructed_ = true;
    if (auto connected = ConnectBindings(objects, IndexNone); !connected) {
        Log::Warning(LogWidgetViewModels,
                     "The view model bindings could not subscribe ({Error}); they run only once",
                     ErrorCodeName(connected.Error()));
    }

    NotifyContextChildren(objects);
}

void WidgetViewModels::OnDestruct(ObjectRegistry& objects, UserWidget&) noexcept {
    connections_.Reset();
    constructed_ = false;
    UnsubscribeCollection(objects);
    LeaveContextParents(objects);
    if (!view_) {
        return;
    }

    // 해석기 소스를 돌려주고(UE ReleaseInstance) 수동이 아닌 소스를 비운다(UE
    // UMVVMView::UninitializeSource — 다음 Construct가 다시 준비한다).
    const auto access = objects.OwnerAccess();
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        if (manual_[index]) {
            continue;
        }

        const ObjectHandle old = sources_.View()[index];
        if (resolved_[index]) {
            resolved_[index] = false;
            ReleaseResolved(objects, index, old);
        }

        if (old.IsNull()) {
            continue;
        }

        if (auto cleared = objects.SetReferenceAt(access, Handle(), sources_, index, {});
            !cleared) {
            Log::Warning(LogWidgetViewModels,
                         "The view model '{Name}' could not be released ({Error})",
                         view_->definitions[index].name.View(), ErrorCodeName(cleared.Error()));
        }
    }

    for (usize index = 0; index < warned_.Size(); ++index) {
        warned_[index] = false;
    }

    // 문맥 자손은 이 소스를 잃는다(UE도 조상 소스가 비면 자손 소스가 비게 된다).
    NotifyContextChildren(objects);
}

Result<void> WidgetViewModels::SetSource(ObjectRegistry& objects, usize index, ObjectHandle model,
                                         bool manual) noexcept {
    const ObjectHandle old = sources_.View()[index];
    auto set = objects.SetReferenceAt(objects.OwnerAccess(), Handle(), sources_, index, model);
    if (!set) {
        return set;
    }

    // 해석기가 만든 옛 소스는 덮기 전에 돌려준다(53.5.1절 10항).
    if (resolved_[index]) {
        resolved_[index] = false;
        ReleaseResolved(objects, index, old);
    }

    manual_[index] = manual;
    for (usize binding = 0; binding < view_->bindings.Size(); ++binding) {
        const auto& compiled = view_->bindings[binding];
        if (compiled.kind == ViewModelSourceKind::Definition && compiled.source == index) {
            warned_[binding] = false;
        }
    }

    Result<void> connected = Result<void>::Success();
    if (constructed_) {
        connected = ConnectBindings(objects, index);
    }

    NotifyContextChildren(objects);
    return connected;
}

void WidgetViewModels::ReleaseResolved(ObjectRegistry& objects, usize index,
                                       ObjectHandle model) noexcept {
    const ObjectHandle resolverHandle = resolvers_.View()[index];
    if (resolverHandle.IsNull() || model.IsNull()) {
        return;
    }

    auto resolver =
        objects.ResolveForWrite<ViewModelResolver>(objects.OwnerAccess(), resolverHandle);
    if (!resolver) {
        Log::Warning(LogWidgetViewModels,
                     "The resolver of view model '{Name}' could not release its object ({Error})",
                     view_->definitions[index].name.View(), ErrorCodeName(resolver.Error()));
        return;
    }

    resolver.Value().Get().Value()->Release(objects, owner_, model);
}

void WidgetViewModels::SubscribeCollection(ObjectRegistry& objects) noexcept {
    bool needed = false;
    for (const auto& definition : view_->definitions) {
        needed = needed || definition.creation == ViewModelCreation::GlobalCollection;
    }

    if (!needed) {
        return;
    }

    collection_ = UserWidget::NearestViewModelCollection(objects, owner_);
    if (collection_.IsNull()) {
        return;
    }

    auto collection =
        objects.ResolveForWrite<ViewModelCollection>(objects.OwnerAccess(), collection_);
    if (!collection) {
        Log::Warning(LogWidgetViewModels,
                     "The view model collection could not be subscribed ({Error}); collection "
                     "changes are not followed",
                     ErrorCodeName(collection.Error()));
        return;
    }

    // 알림이 오면 이 확장을 다시 빌려 처리한다(모음은 바뀐 값을 함께 준다 — 다시 읽지 않는다).
    ObjectRegistry* registry = &objects;
    const ObjectHandle self = Handle();
    auto added = collection.Value().Get().Value()->OnChanged().TryAddLambda(
        [registry, self](TypeId type, StringView name, ObjectHandle model) noexcept {
            auto models =
                registry->ResolveForWrite<WidgetViewModels>(registry->OwnerAccess(), self);
            if (!models) {
                Log::Warning(LogWidgetViewModels,
                             "A view model collection change could not be applied ({Error})",
                             ErrorCodeName(models.Error()));
                return;
            }

            models.Value().Get().Value()->OnCollectionChanged(*registry, type, name, model);
        });
    if (!added) {
        Log::Warning(LogWidgetViewModels,
                     "The view model collection could not be subscribed ({Error}); collection "
                     "changes are not followed",
                     ErrorCodeName(added.Error()));
        return;
    }

    collectionSubscription_ = added.Value();
}

void WidgetViewModels::UnsubscribeCollection(ObjectRegistry& objects) noexcept {
    const ObjectHandle handle = collection_;
    const DelegateHandle subscription = collectionSubscription_;
    collection_ = {};
    collectionSubscription_.Reset();
    if (handle.IsNull() || !subscription.IsValid()) {
        return;
    }

    auto collection = objects.ResolveForWrite<ViewModelCollection>(objects.OwnerAccess(), handle);
    if (!collection) {
        // 모음이 먼저 사라졌으면 구독도 함께 사라졌다.
        if (!ViewModelObjectGone(collection.Error())) {
            Log::Warning(LogWidgetViewModels,
                         "The view model collection subscription could not be removed ({Error})",
                         ErrorCodeName(collection.Error()));
        }

        return;
    }

    (void)collection.Value().Get().Value()->OnChanged().Remove(subscription);
}

void WidgetViewModels::OnCollectionChanged(ObjectRegistry& objects, TypeId type, StringView name,
                                           ObjectHandle model) noexcept {
    if (!constructed_ || !view_) {
        return;
    }

    // 수동으로 설정한 정의는 빼고 같은 (type, name) 정의를 따라 바꾼다(UE
    // HandleViewModelCollectionChanged).
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        const auto& definition = view_->definitions[index];
        if (definition.creation != ViewModelCreation::GlobalCollection || manual_[index] ||
            definition.type != type || definition.collectionName.View() != name ||
            sources_.View()[index] == model) {
            continue;
        }

        if (auto set = SetSource(objects, index, model, false); !set) {
            Log::Warning(LogWidgetViewModels,
                         "The view model '{Name}' could not follow the collection ({Error})",
                         definition.name.View(), ErrorCodeName(set.Error()));
        }
    }
}

void WidgetViewModels::NotifyContextChildren(ObjectRegistry& objects) noexcept {
    if (contextChildren_.IsEmpty()) {
        return;
    }

    // 자손 처리 중 목록이 바뀔 수 있어 사본으로 돈다.
    Array<ObjectHandle> children(contextChildren_.GetAllocator());
    if (auto copied = children.TryAppend(contextChildren_.View()); !copied) {
        Log::Warning(LogWidgetViewModels,
                     "The view model context descendants could not be notified ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    const auto access = objects.OwnerAccess();
    for (const ObjectHandle child : children) {
        auto descendant = objects.ResolveForWrite<WidgetViewModels>(access, child);
        if (descendant) {
            descendant.Value().Get().Value()->OnContextSourceChanged(objects, Handle(),
                                                                     sources_.View());
            continue;
        }

        // 사라진 자손은 목록에서 뺀다.
        if (ViewModelObjectGone(descendant.Error())) {
            for (usize slot = 0; slot < contextChildren_.Size(); ++slot) {
                if (contextChildren_[slot] == child) {
                    (void)contextChildren_.TryRemoveAtSwap(slot);
                    break;
                }
            }

            continue;
        }

        Log::Warning(LogWidgetViewModels,
                     "A view model context descendant could not be notified ({Error})",
                     ErrorCodeName(descendant.Error()));
    }
}

void WidgetViewModels::OnContextSourceChanged(ObjectRegistry& objects, ObjectHandle parent,
                                              Span<const ObjectHandle> sources) noexcept {
    if (!view_) {
        return;
    }

    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        const usize parentIndex = contextIndices_[index];
        if (contextParents_[index] != parent || parentIndex >= sources.Size()) {
            continue;
        }

        const ObjectHandle model = sources[parentIndex];
        if (sources_.View()[index] == model) {
            continue;
        }

        if (auto set = SetSource(objects, index, model, false); !set) {
            Log::Warning(LogWidgetViewModels,
                         "The view model '{Name}' could not follow its ancestor ({Error})",
                         view_->definitions[index].name.View(), ErrorCodeName(set.Error()));
        }
    }
}

void WidgetViewModels::LeaveContextParents(ObjectRegistry& objects) noexcept {
    const auto access = objects.OwnerAccess();
    for (usize index = 0; index < contextParents_.Size(); ++index) {
        const ObjectHandle parent = contextParents_[index];
        if (parent.IsNull()) {
            continue;
        }

        contextParents_[index] = {};
        contextIndices_[index] = IndexNone;
        auto ancestor = objects.ResolveForWrite<WidgetViewModels>(access, parent);
        if (!ancestor) {
            if (!ViewModelObjectGone(ancestor.Error())) {
                Log::Warning(LogWidgetViewModels,
                             "The view model '{Name}' could not leave its ancestor ({Error})",
                             view_->definitions[index].name.View(),
                             ErrorCodeName(ancestor.Error()));
            }

            continue;
        }

        // 같은 조상을 여러 정의가 가리키면 처음 것이 이미 뺐다.
        auto& children = ancestor.Value().Get().Value()->contextChildren_;
        for (usize slot = 0; slot < children.Size(); ++slot) {
            if (children[slot] == Handle()) {
                (void)children.TryRemoveAtSwap(slot);
                break;
            }
        }
    }
}

ObjectHandle WidgetViewModels::BindingSource(usize binding) const noexcept {
    const auto& compiled = view_->bindings[binding];
    switch (compiled.kind) {
    case ViewModelSourceKind::Definition:
        return sources_.View()[compiled.source];
    case ViewModelSourceKind::Widget:
        return nodes_[compiled.source];
    case ViewModelSourceKind::Self:
        return owner_;
    }

    return {};
}

Result<void> WidgetViewModels::ConnectBindings(ObjectRegistry& objects, usize index) noexcept {
    // 구독 묶음은 하나라 소스 하나가 바뀌어도 다시 짓는다. 값은 바뀐 소스의 결합만 실행한다(모두면
    // 정의 순서로 전부 — UE InitializeSourceBindings).
    connections_.Reset();
    auto& allocator = nodes_.GetAllocator();
    auto made = SharedPtr<WidgetModelConnections>::TryMake(allocator, allocator, objects);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    const auto access = objects.OwnerAccess();
    WidgetModelConnections& connections = *made.Value();
    for (usize binding = 0; binding < view_->bindings.Size(); ++binding) {
        const auto& compiled = view_->bindings[binding];
        if (!compiled.enabled) {
            continue;
        }

        // OneWayToSource는 첫 실행이 없다 — UE는 → 대상 결합만 첫 실행한다(53.5.2절 7항).
        const bool toSource = compiled.mode == ViewModelBindingMode::OneWayToSource;
        const bool touched =
            index == IndexNone ||
            (compiled.kind == ViewModelSourceKind::Definition && compiled.source == index);
        const bool run = touched && !toSource;
        const ObjectHandle source = BindingSource(binding);
        const ObjectHandle target = nodes_[compiled.target];
        if (source.IsNull()) {
            const bool optional = compiled.kind == ViewModelSourceKind::Definition &&
                                  view_->definitions[compiled.source].optional;
            if (touched && !optional && !warned_[binding]) {
                warned_[binding] = true;
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} was not executed because its "
                             "source is empty",
                             compiled.id);
            }

            continue;
        }

        if (run) {
            FieldValue value(allocator);
            const PathStep step{compiled.sourceField};
            auto read =
                PathRead(objects, access, PathTarget(source), PropertyPath{{&step, 1}}, value);
            Result<void> applied = read ? compiled.forward.live().Execute(objects, target, value)
                                        : Result<void>::Failure(read.Error());
            if (!applied) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} could not be executed ({Error})",
                             compiled.id, ErrorCodeName(applied.Error()));
            }
        }

        if (compiled.mode == ViewModelBindingMode::OneTime) {
            continue;
        }

        // 구독으로 실행되는 쪽마다 재귀 막기로 감싼다(TwoWay는 두 쪽 — UE도 두 결합이다).
        const bool forwardSide = compiled.mode != ViewModelBindingMode::OneWayToSource;
        const bool reverseSide = compiled.mode == ViewModelBindingMode::TwoWay ||
                                 compiled.mode == ViewModelBindingMode::OneWayToSource;
        auto forward =
            forwardSide
                ? GuardViewModelBinding(allocator, compiled.id, compiled.forward.live())
                : Result<WidgetFieldBindings::Setter>::Success(WidgetFieldBindings::Setter{});
        auto reverse =
            reverseSide
                ? GuardViewModelBinding(allocator, compiled.id,
                                        compiled.hasReverse ? compiled.reverse.live()
                                                            : WidgetModelConnections::FieldWriter(
                                                                  compiled.sourceField))
                : Result<WidgetFieldBindings::Setter>::Success(WidgetFieldBindings::Setter{});
        if (!forward || !reverse) {
            return Result<void>::Failure(!forward ? forward.Error() : reverse.Error());
        }

        Result<void> added = Result<void>::Success();
        if (compiled.mode == ViewModelBindingMode::TwoWay) {
            added =
                connections.AddTwoWay(source, compiled.sourceField, target, compiled.targetField,
                                      Move(forward.Value()), Move(reverse.Value()));
        } else if (compiled.mode == ViewModelBindingMode::OneWayToSource) {
            added = connections.AddToSource(target, compiled.targetField, source,
                                            Move(reverse.Value()));
        } else {
            added = connections.Add(source, compiled.sourceField, target, Move(forward.Value()));
        }

        if (!added) {
            return added;
        }
    }

    auto activated = connections.Activate();
    if (!activated) {
        return activated;
    }

    connections_ = Move(made.Value());
    return Result<void>::Success();
}

} // namespace rocks::ui
