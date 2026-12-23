#include "../Core/ObjectArrayField.h"
#include "ViewModelConversionRunner.h"
#include "ViewModelDeferredBindings.h"
#include "ViewModelInstanceSetup.h"
#include "ViewModelSourcePathWatch.h"
#include "ViewModelSourcePreparation.h"
#include "ViewModelVectorBinding.h"
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>
#include <UiWidget/Binding/WidgetModelConnections.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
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

// 변환의 인자가 모두 상수인지다 — 그런 변환은 실행 시점과 관계없이 Construct 때 한 번만 돈다
// (53.5.3절 7항, 53.5.4절 12항).
bool ViewModelConversionConstantOnly(const ViewModelViewData& view, usize conversion) noexcept {
    for (const auto& argument : view.conversions[conversion].arguments) {
        if (!argument.constant) {
            return false;
        }
    }

    return true;
}

// 결합 한 방향의 실행(재귀 막기 포함 — 53.5.2절 7항)을 만든다.
Result<SharedPtr<ViewModelBindingGuard>>
MakeViewModelGuard(Allocator& allocator, Guid binding,
                   WidgetFieldBindings::Setter setter) noexcept {
    auto made = SharedPtr<ViewModelBindingGuard>::TryMake(allocator);
    if (made) {
        made.Value()->setter = Move(setter);
        made.Value()->binding = binding;
    }

    return made;
}

// 목록 items 객체 배열 결합을 실행한다(53.7.4절 6항 c): end의 field 배열을 읽어 list의
// SetListItems로 바꾼다. guard가 있으면 재진입 막기를 거친다(Construct의 첫 실행은 guard 전이다).
Result<void> ApplyViewModelListItems(ObjectRegistry& objects, ObjectHandle end, Guid field,
                                     ObjectHandle list, ViewModelBindingGuard* guard) noexcept {
    Array<ObjectHandle> items(objects.ObjectAllocator());
    if (auto read = ReadObjectArrayField(objects, end, field, items); !read) {
        return read;
    }

    return guard != nullptr ? guard->RunItems(objects, list, items.View())
                            : ViewModelBindingGuard::ApplyItems(objects, list, items.View());
}

// 칸 넷짜리 struct 결합의 setter다(53.7.5절 6항 c). 통지 값은 쓰지 않고 source에서 결합 경로의 지금
// 끝 객체를 찾아 읽는다. 끝이 비었으면 아무것도 하지 않는다(빈 끝 Warning은 부르는 쪽 몫).
WidgetFieldBindings::Setter ViewModelVectorSetter(const SharedPtr<const ViewModelViewData>& view,
                                                  usize binding, ObjectHandle source) noexcept {
    return WidgetFieldBindings::Setter::CreateLambda(
        [view, binding, source](ObjectRegistry& objects, ObjectHandle target,
                                const FieldValue&) noexcept -> Result<void> {
            const CompiledViewModelBinding& compiled = view->bindings[binding];
            const ObjectHandle end = ViewModelSourcePathWatch::Walk(
                objects, source, Span<const Guid>(compiled.sourcePath, compiled.sourcePathLength));
            return end.IsNull() ? Result<void>::Success()
                                : ApplyViewModelVector(objects, end, compiled.sourceField,
                                                       compiled.vector, target);
        });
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

    if (!prepared) {
        return Result<ObjectHandle>::Failure(prepared.Error());
    }

    instance.view_ = view;
    instance.owner_ = owner;
    return made;
}

WidgetViewModels::WidgetViewModels(Allocator& allocator) noexcept
    : UserWidgetExtension(allocator), sources_(allocator), resolvers_(allocator), nodes_(allocator),
      manual_(allocator), resolved_(allocator), contextParents_(allocator),
      contextIndices_(allocator), contextChildren_(allocator), paths_(allocator),
      argumentPaths_(allocator), definitionPaths_(allocator) {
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

        // 같은 값이면 아무것도 하지 않는다 — 결합을 다시 돌리지 않고 수동 표시도 그대로다(UE
        // MVVMView.cpp 1033행, 53.5.4절 4항).
        if (sources_.View()[index] == model) {
            return Result<void>::Success();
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

    if (sources_.View()[found] == model) {
        return Result<void>::Success();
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
    usize count = connections_ ? connections_->BindingCount() : 0;
    for (const auto& watch : paths_) {
        count += watch ? watch->SubscriptionCount() : 0;
    }

    for (const auto& watch : argumentPaths_) {
        count += watch ? watch->SubscriptionCount() : 0;
    }

    return count;
}

usize WidgetViewModels::ContextChildCount() const noexcept {
    return contextChildren_.Size();
}

usize WidgetViewModels::FlushDelayed(ObjectRegistry& objects) noexcept {
    if (!deferred_ || !view_) {
        return 0;
    }

    // 이번 호출의 실행 기록으로 쓴다(배치 번호 0은 어느 배치와도 다르다 — 다음 배치가 비운다).
    deferred_->executed.Clear();
    deferred_->executedPass = 0;
    const usize ran = RunPending(objects);
    // 남은 것은 붙어 있으면 다음 배치 전에 돈다.
    if (!deferred_->pending.IsEmpty()) {
        deferred_->Schedule();
    }

    return ran;
}

usize WidgetViewModels::PendingDelayedCount() const noexcept {
    return deferred_ ? deferred_->pending.Size() : 0;
}

SharedPtr<UiHostServices> WidgetViewModels::AttachedHost(const UserWidget& owner) noexcept {
    SharedPtr<Element> element = owner.CachedElement();
    return element ? element->FindUiHostServicesRef() : SharedPtr<UiHostServices>();
}

void WidgetViewModels::OnHostAttached(ObjectRegistry&, UserWidget& owner) noexcept {
    // 떼었다 붙였거나 다른 묶음으로 옮겼다 — 옛 사슬을 끊고 지금 묶음에 다시 건다.
    if (constructed_ && deferred_) {
        deferred_->Rebind(AttachedHost(owner));
    }
}

void WidgetViewModels::ContinueDeferred(uint64 generation) noexcept {
    if (!deferred_ || generation != deferred_->generation) {
        return;
    }

    deferred_->frameQueued = false;
    deferred_->Schedule();
}

void WidgetViewModels::RunDeferred(ObjectRegistry& objects, uint64 generation) noexcept {
    if (!deferred_ || !view_ || generation != deferred_->generation) {
        return;
    }

    ViewModelDeferredBindings& state = *deferred_;
    state.layoutQueued = false;
    SharedPtr<UiHostServices> host = state.host.Lock();
    if (!host) {
        return;
    }

    // 아직 그 묶음 아래인지 본다. 떼어졌으면 사슬을 끝낸다(다시 붙으면 OnHostAttached가 건다).
    {
        auto owner = objects.Resolve<UserWidget>(objects.OwnerAccess(), owner_);
        if (!owner || AttachedHost(*owner.Value().Get().Value()) != host) {
            state.host = WeakPtr<UiHostServices>();
            return;
        }
    }

    const uint64 pass = host->LayoutPass();
    if (state.executedPass != pass) {
        state.executed.Clear();
        state.executedPass = pass;
    }

    // UE 순서다(MVVMBindingSubsystem::Tick — 매 프레임 결합 다음 지연 결합).
    if (state.hasTick && state.tickedPass != pass) {
        state.tickedPass = pass;
        RunTick(objects);
    }

    (void)RunPending(objects);
    // 결합이 이 인스턴스를 Destruct했거나 다시 걸었으면 그 세대가 맡는다.
    if (generation == state.generation && (!state.pending.IsEmpty() || state.hasTick)) {
        state.ScheduleNextFrame();
    }
}

usize WidgetViewModels::RunPending(ObjectRegistry& objects) noexcept {
    ViewModelDeferredBindings& state = *deferred_;
    state.flushing = true;
    ROCKS_ON_SCOPE_EXIT {
        state.flushing = false;
    };
    usize ran = 0;
    // 도는 중 든 키는 끝에 붙어 같은 돌기에서 줍는다. 이미 실행한 키는 남긴다(UE
    // AllDelayedBindingsExecutedThisFrame — 다음 프레임).
    for (usize slot = 0; slot < state.pending.Size();) {
        const usize key = state.pending[slot];
        bool done = false;
        for (const usize executed : state.executed) {
            done = done || executed == key;
        }

        if (done) {
            ++slot;
            continue;
        }

        (void)state.pending.TryRemoveAt(slot);
        if (auto noted = state.executed.TryPushBack(key); !noted) {
            Log::Warning(LogWidgetViewModels,
                         "A delayed view model binding could not be recorded ({Error}); it may "
                         "run again this frame",
                         ErrorCodeName(noted.Error()));
        }

        RunDeferredKey(objects, key);
        ++ran;
    }

    return ran;
}

void WidgetViewModels::RunTick(ObjectRegistry& objects) noexcept {
    for (usize binding = 0; binding < view_->bindings.Size(); ++binding) {
        const auto& compiled = view_->bindings[binding];
        if (!compiled.enabled || compiled.execution != ViewModelExecution::Tick) {
            continue;
        }

        if (compiled.conversion != IndexNone &&
            ViewModelConversionConstantOnly(*view_, compiled.conversion)) {
            continue;
        }

        RunDeferredKey(objects, binding * 2);
        RunDeferredKey(objects, binding * 2 + 1);
    }
}

void WidgetViewModels::RunDeferredKey(ObjectRegistry& objects, usize key) noexcept {
    const usize binding = key / 2;
    const bool toSource = key % 2 != 0;
    ViewModelDeferredBindings& state = *deferred_;
    const auto& guards = toSource ? state.reverse : state.forward;
    if (binding >= view_->bindings.Size() || binding >= guards.Size()) {
        return;
    }

    // 실행 중 ConnectBindings가 목록을 새로 지어도 이 실행은 사본 참조로 산다.
    const SharedPtr<ViewModelBindingGuard> guard = guards[binding];
    if (!guard) {
        return;
    }

    // 빈 소스·빈 끝은 결합마다 한 번만 알린다(53.5.4절 11항 — Construct 때 알렸으면 조용하다).
    const auto& compiled = view_->bindings[binding];
    const bool optional = compiled.kind == ViewModelSourceKind::Definition &&
                          view_->definitions[compiled.source].optional;
    if (compiled.conversion != IndexNone) {
        // 변환은 인자를 실행기가 지금 값으로 읽는다(값 인자는 쓰지 않는다 — 53.5.3절 7항).
        const ObjectHandle converted = nodes_[compiled.target];
        if (toSource || converted.IsNull()) {
            return;
        }

        if (auto applied = guard->Run(objects, converted, FieldValue(nodes_.GetAllocator()));
            !applied) {
            Log::Warning(LogWidgetViewModels,
                         "The view model binding {Binding} could not be executed ({Error})",
                         compiled.id, ErrorCodeName(applied.Error()));
        }

        return;
    }

    const ObjectHandle source = BindingEnd(objects, binding);
    const ObjectHandle target = nodes_[compiled.target];
    if (source.IsNull() && !optional && state.FirstEmpty(binding)) {
        Log::Warning(LogWidgetViewModels,
                     "The view model binding {Binding} was not executed because its source or "
                     "source path end is empty",
                     compiled.id);
    }

    if (source.IsNull() || target.IsNull()) {
        return;
    }

    // 목록 items 객체 배열 결합은 배열을 읽어 SetListItems로 바꾼다(53.7.4절 6항 c).
    if (compiled.collection) {
        if (auto applied =
                ApplyViewModelListItems(objects, source, compiled.sourceField, target, guard.Get());
            !applied) {
            Log::Warning(LogWidgetViewModels,
                         "The view model binding {Binding} could not be executed ({Error})",
                         compiled.id, ErrorCodeName(applied.Error()));
        }

        return;
    }

    FieldValue value(nodes_.GetAllocator());
    Result<void> read = Result<void>::Success();
    // 칸 넷짜리 struct 결합은 setter가 소스를 읽는다(53.7.5절 6항 c).
    if (compiled.vector.write == nullptr) {
        const PathStep step{toSource ? compiled.targetField : compiled.sourceField};
        read = PathRead(objects, objects.OwnerAccess(), PathTarget(toSource ? target : source),
                        PropertyPath{{&step, 1}}, value);
    }

    Result<void> applied = read ? guard->Run(objects, toSource ? source : target, value)
                                : Result<void>::Failure(read.Error());
    if (!applied) {
        Log::Warning(LogWidgetViewModels,
                     "The view model binding {Binding} could not be executed ({Error})",
                     compiled.id, ErrorCodeName(applied.Error()));
    }
}

void WidgetViewModels::OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept {
    if (!view_) {
        return;
    }

    // Destruct 없이 다시 Construct되면(앱에 붙은 적 없는 Element를 버리고 TakeElement를 다시 부른
    // 경우) 앞 상태를 먼저 정리한다 — 구독·해석기 짝을 깨지 않게(53.5.4절 1항).
    if (constructed_) {
        OnDestruct(objects, owner);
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
    WatchDefinitionPaths(objects);
    if (auto connected = ConnectBindings(objects, IndexNone); !connected) {
        Log::Warning(LogWidgetViewModels,
                     "The view model bindings could not subscribe ({Error}); they run only once",
                     ErrorCodeName(connected.Error()));
    }

    // 이미 트리에 붙은 채 Construct됐으면(실행 중 AddExtension) 지금 묶음에 건다. 보통은 붙을 때
    // OnHostAttached가 건다.
    if (deferred_) {
        deferred_->Rebind(AttachedHost(owner));
    }

    NotifyContextChildren(objects);
}

void WidgetViewModels::OnDestruct(ObjectRegistry& objects, UserWidget&) noexcept {
    connections_.Reset();
    paths_.Clear();
    argumentPaths_.Clear();
    definitionPaths_.Clear();
    // 대기 중인 지연 결합을 버리고 사슬을 끊는다(UE RemoveDelayedBindings).
    if (deferred_) {
        deferred_->Reset();
    }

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
        if (BindingUsesDefinition(binding, index)) {
            if (deferred_) {
                deferred_->ClearEmpty(binding);
            }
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
    bool follow = false;
    for (const auto& definition : view_->definitions) {
        needed = needed || definition.creation == ViewModelCreation::GlobalCollection;
        follow = follow || definition.followCollection;
    }

    if (!needed) {
        return;
    }

    collection_ = UserWidget::NearestViewModelCollection(objects, owner_);
    // 바뀜을 따르는 정의가 있을 때만 구독한다(UE bGlobalViewModelCollectionUpdate — 53.5.4절 2항).
    if (collection_.IsNull() || !follow) {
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
    // 이 확장이 Destruct 없이 사라졌으면 Warning 없이 자기 구독을 뗀다(53.5.4절 1항) — 알림
    // 중에는 모음이 살아 있고 MulticastDelegate는 전달 중 제거가 안전하다. 구독 handle은 추가 뒤에
    // 칸에 넣는다.
    auto cell = SharedPtr<DelegateHandle>::TryMake(objects.ObjectAllocator());
    if (!cell) {
        Log::Warning(LogWidgetViewModels,
                     "The view model collection could not be subscribed ({Error}); collection "
                     "changes are not followed",
                     ErrorCodeName(cell.Error()));
        return;
    }

    ObjectRegistry* registry = &objects;
    const ObjectHandle self = Handle();
    MulticastDelegate<ViewModelCollection::ChangedSignature>* event =
        &collection.Value().Get().Value()->OnChanged();
    auto added = event->TryAddLambda([registry, self, event,
                                      handle = cell.Value()](TypeId type, StringView name,
                                                             ObjectHandle model) noexcept {
        auto models = registry->ResolveForWrite<WidgetViewModels>(registry->OwnerAccess(), self);
        if (!models) {
            if (ViewModelObjectGone(models.Error())) {
                if (handle->IsValid()) {
                    (void)event->Remove(*handle);
                }

                return;
            }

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

    *cell.Value() = added.Value();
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
        if (definition.creation != ViewModelCreation::GlobalCollection ||
            !definition.followCollection || manual_[index] || definition.type != type ||
            definition.collectionName.View() != name || sources_.View()[index] == model) {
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

ObjectHandle WidgetViewModels::SourceHandle(ViewModelSourceKind kind, usize source) const noexcept {
    switch (kind) {
    case ViewModelSourceKind::Definition:
        return sources_.View()[source];
    case ViewModelSourceKind::Widget:
        return nodes_[source];
    case ViewModelSourceKind::Self:
        return owner_;
    }

    return {};
}

bool WidgetViewModels::BindingUsesDefinition(usize binding, usize index) const noexcept {
    const auto& compiled = view_->bindings[binding];
    if (compiled.conversion == IndexNone) {
        return compiled.kind == ViewModelSourceKind::Definition && compiled.source == index;
    }

    for (const auto& argument : view_->conversions[compiled.conversion].arguments) {
        if (!argument.constant && argument.kind == ViewModelSourceKind::Definition &&
            argument.source == index) {
            return true;
        }
    }

    return false;
}

ObjectHandle WidgetViewModels::BindingSource(usize binding) const noexcept {
    const auto& compiled = view_->bindings[binding];
    return SourceHandle(compiled.kind, compiled.source);
}

ObjectHandle WidgetViewModels::BindingEnd(ObjectRegistry& objects, usize binding) const noexcept {
    const ObjectHandle root = BindingSource(binding);
    const auto& compiled = view_->bindings[binding];
    if (compiled.sourcePathLength == 0 || root.IsNull()) {
        return root;
    }

    if (binding < paths_.Size() && paths_[binding]) {
        return paths_[binding]->Leaf();
    }

    return ViewModelSourcePathWatch::Walk(
        objects, root, Span<const Guid>(compiled.sourcePath, compiled.sourcePathLength));
}

void WidgetViewModels::WatchDefinitionPaths(ObjectRegistry& objects) noexcept {
    definitionPaths_.Clear();
    if (auto sized = definitionPaths_.TryResize(view_->definitions.Size()); !sized) {
        Log::Warning(LogWidgetViewModels,
                     "The view model paths could not be watched ({Error}); path changes are not "
                     "followed",
                     ErrorCodeName(sized.Error()));
        return;
    }

    auto& allocator = nodes_.GetAllocator();
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        const auto& definition = view_->definitions[index];
        if (definition.creation != ViewModelCreation::PropertyPath || definition.path.IsEmpty()) {
            continue;
        }

        auto watch = SharedPtr<ViewModelSourcePathWatch>::TryMake(allocator, objects);
        Result<void> started =
            watch ? Result<void>::Success() : Result<void>::Failure(watch.Error());
        if (started) {
            ViewModelSourcePathWatch::Setup setup;
            setup.binding = definition.id;
            setup.root = owner_;
            setup.path = definition.path.View();
            setup.definition = index;
            setup.owner = Handle();
            setup.optional = definition.optional;
            started = ViewModelSourcePathWatch::Start(watch.Value(), setup);
        }

        if (!started) {
            Log::Warning(LogWidgetViewModels,
                         "The view model '{Name}' path could not be watched ({Error}); its path "
                         "changes are not followed",
                         definition.name.View(), ErrorCodeName(started.Error()));
            continue;
        }

        definitionPaths_[index] = Move(watch.Value());
    }
}

void WidgetViewModels::OnDefinitionPathChanged(ObjectRegistry& objects, usize index) noexcept {
    // 수동으로 설정한 정의는 그대로 둔다(53.5.1절 10항).
    if (!constructed_ || !view_ || index >= view_->definitions.Size() || manual_[index]) {
        return;
    }

    const ObjectHandle source = ViewModelSourcePreparation::Prepare(objects, *this, index);
    if (source == sources_.View()[index]) {
        return;
    }

    if (auto set = SetSource(objects, index, source, false); !set) {
        Log::Warning(LogWidgetViewModels,
                     "The view model '{Name}' could not follow its path ({Error})",
                     view_->definitions[index].name.View(), ErrorCodeName(set.Error()));
    }
}

Result<void> WidgetViewModels::ConnectBindings(ObjectRegistry& objects, usize index) noexcept {
    // 구독 묶음은 하나라 소스 하나가 바뀌어도 다시 짓는다. 값은 바뀐 소스의 결합만 실행한다(모두면
    // 정의 순서로 전부 — UE InitializeSourceBindings).
    connections_.Reset();
    paths_.Clear();
    argumentPaths_.Clear();
    auto& allocator = nodes_.GetAllocator();
    if (auto sized = paths_.TryResize(view_->bindings.Size()); !sized) {
        return sized;
    }

    auto made = SharedPtr<WidgetModelConnections>::TryMake(allocator, allocator, objects);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 지연·매 프레임 상태는 인스턴스에 하나다. 방향별 실행은 다시 짓는다(대기 목록은 남는다).
    if (!deferred_) {
        auto state = SharedPtr<ViewModelDeferredBindings>::TryMake(allocator, allocator);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        state.Value()->objects = &objects;
        state.Value()->self = Handle();
        state.Value()->weakSelf = WeakPtr<ViewModelDeferredBindings>(state.Value());
        deferred_ = Move(state.Value());
    }

    ViewModelDeferredBindings& state = *deferred_;
    state.forward.Clear();
    state.reverse.Clear();
    state.hasTick = false;
    if (auto sized = state.forward.TryResize(view_->bindings.Size()); !sized) {
        return sized;
    }

    if (auto sized = state.reverse.TryResize(view_->bindings.Size()); !sized) {
        return sized;
    }

    const auto access = objects.OwnerAccess();
    WidgetModelConnections& connections = *made.Value();
    // 구독 delegate는 모두 결합 guard를 거친다 — 재귀는 guard가 막고 알린다(53.5.4절 8항).
    connections.AllowReentrantSetters();
    for (usize binding = 0; binding < view_->bindings.Size(); ++binding) {
        const auto& compiled = view_->bindings[binding];
        if (!compiled.enabled) {
            continue;
        }

        if (compiled.conversion != IndexNone) {
            if (auto connected = ConnectConversion(objects, binding, index, connections);
                !connected) {
                return connected;
            }

            continue;
        }

        // OneWayToSource는 첫 실행이 없다 — UE는 → 대상 결합만 첫 실행한다(53.5.2절 7항).
        const bool toSource = compiled.mode == ViewModelBindingMode::OneWayToSource;
        const bool touched = index == IndexNone || BindingUsesDefinition(binding, index);
        const bool run = touched && !toSource;
        const ObjectHandle source = BindingSource(binding);
        const ObjectHandle target = nodes_[compiled.target];
        const bool optional = compiled.kind == ViewModelSourceKind::Definition &&
                              view_->definitions[compiled.source].optional;
        if (source.IsNull()) {
            if (touched && !optional && state.FirstEmpty(binding)) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} was not executed because its "
                             "source is empty",
                             compiled.id);
            }

            continue;
        }

        // 긴 경로는 끝 객체를 읽는다(53.5.3절 6항). 끝이 비었으면 실행하지 않고 한 번 알린다.
        const Span<const Guid> path(compiled.sourcePath, compiled.sourcePathLength);
        const ObjectHandle end =
            path.IsEmpty() ? source : ViewModelSourcePathWatch::Walk(objects, source, path);
        // OneWayToSource도 알린다(첫 실행은 없지만 역방향 쓰기가 닿을 곳이 없다 — 53.5.4절 11항).
        if (end.IsNull()) {
            if (touched && !optional && state.FirstEmpty(binding)) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} was not executed because its "
                             "source path ends at an empty reference",
                             compiled.id);
            }
        } else if (run && compiled.collection) {
            // Construct의 첫 실행만 바로 한다 — 소스 재지정(통지 안일 수 있다)은 아래에서 지연
            // 대기에 넣는다(53.7.4절 6항 c).
            if (index == IndexNone) {
                if (auto applied = ApplyViewModelListItems(objects, end, compiled.sourceField,
                                                           target, nullptr);
                    !applied) {
                    Log::Warning(LogWidgetViewModels,
                                 "The view model binding {Binding} could not be executed ({Error})",
                                 compiled.id, ErrorCodeName(applied.Error()));
                }
            }
        } else if (run && compiled.vector.write != nullptr) {
            if (auto applied = ApplyViewModelVector(objects, end, compiled.sourceField,
                                                    compiled.vector, target);
                !applied) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} could not be executed ({Error})",
                             compiled.id, ErrorCodeName(applied.Error()));
            }
        } else if (run) {
            FieldValue value(allocator);
            const PathStep step{compiled.sourceField};
            auto read = PathRead(objects, access, PathTarget(end), PropertyPath{{&step, 1}}, value);
            Result<void> applied = read ? compiled.forward.live().Execute(objects, target, value)
                                        : Result<void>::Failure(read.Error());
            if (!applied) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} could not be executed ({Error})",
                             compiled.id, ErrorCodeName(applied.Error()));
            }
        }

        // 목록 items 결합의 소스 재지정은 다음 배치 전에 한 번 반영한다(OneTime도 guard를 둔다).
        const bool queueItems = run && compiled.collection && index != IndexNone && !end.IsNull();
        if (compiled.mode == ViewModelBindingMode::OneTime && !queueItems) {
            continue;
        }

        // 구독으로 실행되는 쪽마다 재귀 막기로 감싼다(TwoWay는 두 쪽 — UE도 두 결합이다).
        const bool forwardSide = compiled.mode != ViewModelBindingMode::OneWayToSource;
        const bool reverseSide = compiled.mode == ViewModelBindingMode::TwoWay ||
                                 compiled.mode == ViewModelBindingMode::OneWayToSource;
        if (forwardSide) {
            // 목록 items 결합은 setter 없이 RunItems로 실행한다(53.7.4절 6항 c — forward가 비었다).
            // 칸 넷짜리 struct 결합은 소스를 직접 읽는 setter다.
            WidgetFieldBindings::Setter setter;
            if (compiled.vector.write != nullptr) {
                setter = ViewModelVectorSetter(view_, binding, source);
            } else if (!compiled.collection) {
                setter = compiled.forward.live();
            }

            auto guard = MakeViewModelGuard(allocator, compiled.id, Move(setter));
            if (!guard) {
                return Result<void>::Failure(guard.Error());
            }

            state.forward[binding] = Move(guard.Value());
        }

        if (reverseSide) {
            auto guard = MakeViewModelGuard(
                allocator, compiled.id,
                compiled.hasReverse ? compiled.reverse.live()
                                    : WidgetModelConnections::FieldWriter(compiled.sourceField));
            if (!guard) {
                return Result<void>::Failure(guard.Error());
            }

            state.reverse[binding] = Move(guard.Value());
        }

        if (queueItems) {
            state.Queue(binding * 2);
        }

        if (compiled.mode == ViewModelBindingMode::OneTime) {
            continue;
        }

        // Tick 결합은 통지를 구독하지 않고 매 프레임 돈다(UE ExecuteTickBindings).
        if (compiled.execution == ViewModelExecution::Tick) {
            state.hasTick = true;
            continue;
        }

        const bool valueless = compiled.collection || compiled.vector.write != nullptr;
        // 긴 경로는 감시자가 단계·끝·역방향 구독을 쥔다(53.5.3절 6항).
        if (!path.IsEmpty()) {
            auto watch = SharedPtr<ViewModelSourcePathWatch>::TryMake(allocator, objects);
            if (!watch) {
                return Result<void>::Failure(watch.Error());
            }

            ViewModelSourcePathWatch::Setup setup;
            setup.binding = compiled.id;
            setup.root = source;
            setup.path = path;
            setup.sourceField = compiled.sourceField;
            setup.target = target;
            setup.targetField = compiled.targetField;
            setup.execution = compiled.execution;
            setup.key = binding * 2;
            setup.optional = optional;
            setup.valueless = valueless;
            setup.forward = state.forward[binding];
            setup.reverse = state.reverse[binding];
            setup.deferred = deferred_;
            if (auto started = ViewModelSourcePathWatch::Start(watch.Value(), setup); !started) {
                return started;
            }

            paths_[binding] = Move(watch.Value());
            continue;
        }

        auto forward = ViewModelDeferredBindings::NotifySetter(state.forward[binding], deferred_,
                                                               compiled.execution, binding * 2);
        auto reverse = ViewModelDeferredBindings::NotifySetter(state.reverse[binding], deferred_,
                                                               compiled.execution, binding * 2 + 1);
        Result<void> added = Result<void>::Success();
        if (compiled.mode == ViewModelBindingMode::TwoWay) {
            added = connections.AddTwoWay(source, compiled.sourceField, target,
                                          compiled.targetField, Move(forward), Move(reverse));
        } else if (compiled.mode == ViewModelBindingMode::OneWayToSource) {
            added = connections.AddToSource(target, compiled.targetField, source, Move(reverse));
        } else if (valueless) {
            // 객체 배열과 struct는 FieldValue에 실을 수 없다 — 값 없이 알려 실행이 읽는다.
            added = connections.AddChange(source, compiled.sourceField, target, Move(forward));
        } else {
            added = connections.Add(source, compiled.sourceField, target, Move(forward));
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
    // 새로 생긴 Tick 결합이면 붙어 있는 동안 배치 전 처리를 건다.
    if (state.hasTick) {
        state.Schedule();
    }

    return Result<void>::Success();
}

Result<void> WidgetViewModels::ConnectConversion(ObjectRegistry& objects, usize binding,
                                                 usize index,
                                                 WidgetModelConnections& connections) noexcept {
    const auto& compiled = view_->bindings[binding];
    const auto& conversion = view_->conversions[compiled.conversion];
    auto& allocator = nodes_.GetAllocator();
    ViewModelDeferredBindings& state = *deferred_;
    const ObjectHandle target = nodes_[compiled.target];
    // 인자마다 소스 handle을 정하고, 지금 끝이 빈 인자가 있는지 본다(선택 정의 인자만 비었으면
    // 알리지 않는다).
    Array<ObjectHandle> roots(allocator);
    if (auto sized = roots.TryResize(conversion.arguments.Size()); !sized) {
        return sized;
    }

    bool empty = false;
    bool emptyOptional = true;
    for (usize argument = 0; argument < conversion.arguments.Size(); ++argument) {
        const auto& item = conversion.arguments[argument];
        if (item.constant) {
            continue;
        }

        roots[argument] = SourceHandle(item.kind, item.source);
        const ObjectHandle end =
            roots[argument].IsNull()
                ? ObjectHandle{}
                : ViewModelSourcePathWatch::Walk(objects, roots[argument],
                                                 Span<const Guid>(item.path, item.pathLength));
        if (end.IsNull()) {
            empty = true;
            emptyOptional = emptyOptional && item.kind == ViewModelSourceKind::Definition &&
                            view_->definitions[item.source].optional;
        }
    }

    auto runner = ViewModelConversionRunner::Create(allocator, objects, view_, compiled.conversion,
                                                    roots.View(), owner_, compiled.forward.live());
    if (!runner) {
        return Result<void>::Failure(runner.Error());
    }

    if (index == IndexNone || BindingUsesDefinition(binding, index)) {
        if (empty) {
            if (!emptyOptional && state.FirstEmpty(binding)) {
                Log::Warning(LogWidgetViewModels,
                             "The view model binding {Binding} was not executed because a "
                             "conversion argument source is empty",
                             compiled.id);
            }
        } else if (auto ran = runner.Value()->Execute(objects, target); !ran) {
            Log::Warning(LogWidgetViewModels,
                         "The view model binding {Binding} could not be executed ({Error})",
                         compiled.id, ErrorCodeName(ran.Error()));
        }
    }

    if (compiled.mode == ViewModelBindingMode::OneTime) {
        return Result<void>::Success();
    }

    // 인자 통지는 값 대신 실행기를 부른다(재귀 막기 포함 — 지연은 대기열 키 하나). 인자 끝이
    // 비어 실행하지 못하면 결합마다 한 번 알린다(53.5.4절 11항 — 인자마다가 아니다). 캡처가 inline
    // 용량을 넘어 연결 때 한 번 allocator에 담는다.
    auto forward = WidgetFieldBindings::Setter::TryCreateLambda(
        allocator, [run = runner.Value(), weak = WeakPtr<ViewModelDeferredBindings>(deferred_),
                    binding, id = compiled.id](ObjectRegistry& registry, ObjectHandle written,
                                               const FieldValue&) noexcept {
            auto ran = run->Execute(registry, written);
            if (!ran) {
                return Result<void>::Failure(ran.Error());
            }

            if (!ran.Value() && !run->LastEmptyWasOptional()) {
                SharedPtr<ViewModelDeferredBindings> state = weak.Lock();
                if (state && state->FirstEmpty(binding)) {
                    Log::Warning(LogWidgetViewModels,
                                 "The view model binding {Binding} was not executed because a "
                                 "conversion argument source is empty",
                                 id);
                }
            }

            return Result<void>::Success();
        });
    if (!forward) {
        return Result<void>::Failure(forward.Error());
    }

    auto guard = MakeViewModelGuard(allocator, compiled.id, Move(forward.Value()));
    if (!guard) {
        return Result<void>::Failure(guard.Error());
    }

    state.forward[binding] = Move(guard.Value());
    // 상수 인자만 있으면 Construct 때 한 번으로 끝난다(Tick이어도 매 프레임 목록에 넣지 않는다).
    if (ViewModelConversionConstantOnly(*view_, compiled.conversion)) {
        return Result<void>::Success();
    }

    if (compiled.execution == ViewModelExecution::Tick) {
        state.hasTick = true;
        return Result<void>::Success();
    }

    for (usize argument = 0; argument < conversion.arguments.Size(); ++argument) {
        const auto& item = conversion.arguments[argument];
        const ObjectHandle root = roots[argument];
        if (item.constant || root.IsNull()) {
            continue;
        }

        if (item.pathLength == 0) {
            auto added = connections.Add(
                root, item.field, target,
                ViewModelDeferredBindings::NotifySetter(state.forward[binding], deferred_,
                                                        compiled.execution, binding * 2));
            if (!added) {
                return added;
            }

            continue;
        }

        auto watch = SharedPtr<ViewModelSourcePathWatch>::TryMake(allocator, objects);
        if (!watch) {
            return Result<void>::Failure(watch.Error());
        }

        ViewModelSourcePathWatch::Setup setup;
        setup.binding = compiled.id;
        setup.root = root;
        setup.path = Span<const Guid>(item.path, item.pathLength);
        setup.sourceField = item.field;
        setup.target = target;
        setup.targetField = compiled.targetField;
        setup.execution = compiled.execution;
        setup.key = binding * 2;
        setup.optional = item.kind == ViewModelSourceKind::Definition &&
                         view_->definitions[item.source].optional;
        setup.forward = state.forward[binding];
        setup.deferred = deferred_;
        if (auto started = ViewModelSourcePathWatch::Start(watch.Value(), setup); !started) {
            return started;
        }

        if (auto kept = argumentPaths_.TryPushBack(Move(watch.Value())); !kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
