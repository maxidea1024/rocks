#include "ViewModelInstanceSetup.h"
#include "../Extensions/ExtensionObjectName.h"
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>
#include <UiWidget/Binding/WidgetModelConnections.h>
#include <UiWidget/Core/UserWidget.h>

#include <Core/Diagnostics/Log.h>
#include <Object/PropertyPath.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetViewModels{"UiWidget.ViewModel"};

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
    Array<ObjectHandle> empty(stage.ObjectAllocator());
    Result<void> prepared = empty.TryResize(view->definitions.Size());
    if (prepared) {
        prepared = stage.AssignReferences(made.Value(), instance.sources_, empty.View());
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
        prepared = instance.manual_.TryResize(view->definitions.Size());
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
    : UserWidgetExtension(allocator), sources_(allocator), nodes_(allocator), manual_(allocator),
      warned_(allocator) {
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

void WidgetViewModels::OnConstruct(ObjectRegistry& objects, UserWidget& owner) noexcept {
    if (!view_) {
        return;
    }

    owner_ = owner.Handle();
    const auto access = objects.OwnerAccess();
    // 수동으로 설정한 소스는 그대로 두고 나머지를 준비한다(UE UMVVMView::InitializeSource).
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        const auto& definition = view_->definitions[index];
        if (manual_[index] || definition.creation != ViewModelCreation::CreateInstance) {
            continue;
        }

        // 옛 Construct의 객체가 GC 전이라 이름을 쥐고 있을 수 있어 빈 이름을 고른다.
        StringBuilder<> name(objects.ObjectAllocator());
        Result<void> stored = FindFreeChildName(objects, owner_, definition.name.View(), name);
        if (stored) {
            auto created = objects.NewObject<Object>(access, definition.type, owner_, name.View());
            stored = created ? objects.SetReferenceAt(access, Handle(), sources_, index,
                                                      created.Value().Handle())
                             : Result<void>::Failure(created.Error());
        }

        if (!stored) {
            Log::Warning(LogWidgetViewModels,
                         "The view model '{Name}' could not be created ({Error}); its bindings "
                         "do not run",
                         definition.name.View(), ErrorCodeName(stored.Error()));
        }
    }

    constructed_ = true;
    if (auto connected = ConnectBindings(objects, IndexNone); !connected) {
        Log::Warning(LogWidgetViewModels,
                     "The view model bindings could not subscribe ({Error}); they run only once",
                     ErrorCodeName(connected.Error()));
    }
}

void WidgetViewModels::OnDestruct(ObjectRegistry& objects, UserWidget&) noexcept {
    connections_.Reset();
    constructed_ = false;
    if (!view_) {
        return;
    }

    // 수동이 아닌 소스를 비운다(UE UMVVMView::UninitializeSource — 다음 Construct가 다시 준비한다).
    const auto access = objects.OwnerAccess();
    for (usize index = 0; index < view_->definitions.Size(); ++index) {
        if (manual_[index]) {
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
}

Result<void> WidgetViewModels::SetSource(ObjectRegistry& objects, usize index, ObjectHandle model,
                                         bool manual) noexcept {
    auto set = objects.SetReferenceAt(objects.OwnerAccess(), Handle(), sources_, index, model);
    if (!set) {
        return set;
    }

    manual_[index] = manual;
    for (usize binding = 0; binding < view_->bindings.Size(); ++binding) {
        const auto& compiled = view_->bindings[binding];
        if (compiled.kind == ViewModelSourceKind::Definition && compiled.source == index) {
            warned_[binding] = false;
        }
    }

    if (!constructed_) {
        return Result<void>::Success();
    }

    return ConnectBindings(objects, index);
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

        const bool run = index == IndexNone || (compiled.kind == ViewModelSourceKind::Definition &&
                                                compiled.source == index);
        const ObjectHandle source = BindingSource(binding);
        const ObjectHandle target = nodes_[compiled.target];
        if (source.IsNull()) {
            const bool optional = compiled.kind == ViewModelSourceKind::Definition &&
                                  view_->definitions[compiled.source].optional;
            if (run && !optional && !warned_[binding]) {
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

        Result<void> added = Result<void>::Success();
        if (compiled.mode == ViewModelBindingMode::TwoWay) {
            added = connections.AddTwoWay(
                source, compiled.sourceField, target, compiled.targetField, compiled.forward.live(),
                compiled.hasReverse ? compiled.reverse.live() : WidgetFieldBindings::Setter{});
        } else {
            added = connections.Add(source, compiled.sourceField, target, compiled.forward.live());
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
