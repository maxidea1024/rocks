#include "ViewModelSourcePreparation.h"
#include "../Extensions/ExtensionObjectName.h"
#include "ViewModelViewData.h"
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelCollection.h>
#include <UiWidget/ViewModel/ViewModelCollection.generated.h>
#include <UiWidget/ViewModel/ViewModelResolver.generated.h>
#include <UiWidget/ViewModel/WidgetViewModels.h>
#include <UiWidget/ViewModel/WidgetViewModels.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Object/PropertyPath.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogViewModelSources{"UiWidget.ViewModel"};
// 해석기 객체 이름의 바탕이다(같은 이름이 있으면 _2, _3 …).
constexpr StringView ViewModelResolverObjectName = "Resolver";
// CreateInstance 이름 번호가 밖에서 만든 객체와 겹칠 때 더 볼 번호 수의 상한이다.
constexpr usize MaxCreatedNameAttempts = 64;

// handle 클래스가 type 파생인지 본다. 읽지 못하면 그 오류다.
Result<bool> ViewModelSourceIsA(ObjectRegistry& objects, ObjectHandle model, TypeId type) noexcept {
    auto modelType = objects.AcquireType(objects.OwnerAccess(), model);
    if (!modelType) {
        return Result<bool>::Failure(modelType.Error());
    }

    return Result<bool>::Success(modelType.Value().IsA(type));
}

} // namespace

ObjectHandle ViewModelSourcePreparation::Prepare(ObjectRegistry& objects, WidgetViewModels& models,
                                                 usize index) noexcept {
    switch (models.view_->definitions[index].creation) {
    case ViewModelCreation::Manual:
        return {};
    case ViewModelCreation::CreateInstance:
        return CreateInstance(objects, models, index);
    case ViewModelCreation::GlobalCollection:
        return FromCollection(objects, models, index);
    case ViewModelCreation::PropertyPath:
        return FromPath(objects, models, index);
    case ViewModelCreation::Resolver:
        return FromResolver(objects, models, index);
    case ViewModelCreation::Context:
        return FromContext(objects, models, index);
    }

    Log::Warning(LogViewModelSources, "The view model '{Name}' has an unknown creation kind",
                 models.view_->definitions[index].name.View());
    return {};
}

ObjectHandle ViewModelSourcePreparation::CreateInstance(ObjectRegistry& objects,
                                                        WidgetViewModels& models,
                                                        usize index) noexcept {
    const auto& definition = models.view_->definitions[index];
    // 옛 Construct의 객체가 GC 전이라 이름을 쥐고 있을 수 있어 인스턴스 번호로 새 이름을 만든다
    // (53.5.4절 3항 — 빈 이름을 차례로 찾지 않는다). 밖에서 만든 객체가 그 이름을 쓰면 다음 번호다.
    StringBuilder<> name(objects.ObjectAllocator());
    Result<void> named = Result<void>::Failure(ErrorCode::CapacityExceeded);
    for (usize attempt = 0; attempt < MaxCreatedNameAttempts; ++attempt) {
        name.Clear();
        named = name.TryAppendFormat("{}_{}", definition.name.View(), ++models.createdNames_);
        if (!named) {
            break;
        }

        auto taken = objects.IsNameTaken(objects.OwnerAccess(), models.owner_, name.View());
        if (!taken) {
            named = Result<void>::Failure(taken.Error());
            break;
        }

        if (!taken.Value()) {
            break;
        }

        named = Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (named) {
        auto created = objects.NewObject<Object>(objects.OwnerAccess(), definition.type,
                                                 models.owner_, name.View());
        if (created) {
            return created.Value().Handle();
        }

        named = Result<void>::Failure(created.Error());
    }

    Log::Warning(LogViewModelSources,
                 "The view model '{Name}' could not be created ({Error}); its bindings do not run",
                 definition.name.View(), ErrorCodeName(named.Error()));
    return {};
}

ObjectHandle ViewModelSourcePreparation::FromCollection(ObjectRegistry& objects,
                                                        WidgetViewModels& models,
                                                        usize index) noexcept {
    const auto& definition = models.view_->definitions[index];
    if (models.collection_.IsNull()) {
        if (!definition.optional) {
            Log::Warning(LogViewModelSources,
                         "The view model '{Name}' needs a view model collection: set one with "
                         "UserWidget::SetViewModelCollection on this widget or an ancestor",
                         definition.name.View());
        }

        return {};
    }

    auto collection =
        objects.Resolve<ViewModelCollection>(objects.OwnerAccess(), models.collection_);
    if (!collection) {
        Log::Warning(LogViewModelSources,
                     "The view model collection for '{Name}' could not be read ({Error})",
                     definition.name.View(), ErrorCodeName(collection.Error()));
        return {};
    }

    const ObjectHandle found =
        collection.Value().Get().Value()->Find(definition.type, definition.collectionName.View());
    if (found.IsNull() && !definition.optional) {
        Log::Warning(LogViewModelSources,
                     "The view model '{Name}' was not found in the view model collection as "
                     "'{Entry}'",
                     definition.name.View(), definition.collectionName.View());
    }

    return found;
}

ObjectHandle ViewModelSourcePreparation::FromPath(ObjectRegistry& objects, WidgetViewModels& models,
                                                  usize index) noexcept {
    const auto& definition = models.view_->definitions[index];
    const auto access = objects.OwnerAccess();
    ObjectHandle current = models.owner_;
    // 한 단계씩 읽는다 — 끝이 아닌 단계의 객체 참조가 다음 단계의 시작이다(53.5.1절 10항).
    for (const Guid& field : definition.path) {
        FieldValue value(objects.ObjectAllocator());
        const PathStep step{field};
        auto read = PathRead(objects, access, PathTarget(current), PropertyPath{{&step, 1}}, value);
        if (!read) {
            Log::Warning(LogViewModelSources,
                         "The view model '{Name}' path step {Field} could not be read ({Error})",
                         definition.name.View(), field, ErrorCodeName(read.Error()));
            return {};
        }

        if (value.kind != ValueKind::ObjectReference &&
            value.kind != ValueKind::WeakObjectReference) {
            Log::Warning(LogViewModelSources,
                         "The view model '{Name}' path step {Field} is not an object reference",
                         definition.name.View(), field);
            return {};
        }

        current = value.reference;
        if (current.IsNull()) {
            if (!definition.optional) {
                Log::Warning(
                    LogViewModelSources,
                    "The view model '{Name}' path evaluated to an empty reference at {Field}",
                    definition.name.View(), field);
            }

            return {};
        }
    }

    auto matches = ViewModelSourceIsA(objects, current, definition.type);
    if (!matches || !matches.Value()) {
        Log::Warning(
            LogViewModelSources,
            "The view model '{Name}' path does not end at an object of its class ({Error})",
            definition.name.View(),
            ErrorCodeName(matches ? ErrorCode::TypeMismatch : matches.Error()));
        return {};
    }

    return current;
}

ObjectHandle ViewModelSourcePreparation::FromResolver(ObjectRegistry& objects,
                                                      WidgetViewModels& models,
                                                      usize index) noexcept {
    const auto& definition = models.view_->definitions[index];
    const auto access = objects.OwnerAccess();
    ObjectHandle resolverHandle = models.resolvers_.View()[index];
    if (resolverHandle.IsNull()) {
        // 해석기 객체는 인스턴스마다 하나다(첫 Construct에서 만들고 다음 Construct가 다시 쓴다).
        StringBuilder<> name(objects.ObjectAllocator());
        Result<void> made =
            FindFreeChildName(objects, models.Handle(), ViewModelResolverObjectName, name);
        if (made) {
            auto created = objects.NewObject<Object>(access, definition.resolver, models.Handle(),
                                                     name.View());
            made = created ? objects.SetReferenceAt(access, models.Handle(), models.resolvers_,
                                                    index, created.Value().Handle())
                           : Result<void>::Failure(created.Error());
        }

        if (!made) {
            Log::Warning(LogViewModelSources,
                         "The resolver of view model '{Name}' could not be created ({Error})",
                         definition.name.View(), ErrorCodeName(made.Error()));
            return {};
        }

        resolverHandle = models.resolvers_.View()[index];
    }

    auto resolver = objects.ResolveForWrite<ViewModelResolver>(access, resolverHandle);
    if (!resolver) {
        Log::Warning(LogViewModelSources,
                     "The resolver of view model '{Name}' could not be used ({Error})",
                     definition.name.View(), ErrorCodeName(resolver.Error()));
        return {};
    }

    auto resolved =
        resolver.Value().Get().Value()->Resolve(objects, models.owner_, definition.type);
    if (!resolved) {
        Log::Warning(LogViewModelSources, "The resolver of view model '{Name}' failed ({Error})",
                     definition.name.View(), ErrorCodeName(resolved.Error()));
        return {};
    }

    const ObjectHandle model = resolved.Value();
    if (model.IsNull()) {
        if (!definition.optional) {
            Log::Warning(LogViewModelSources,
                         "The resolver of view model '{Name}' returned no object",
                         definition.name.View());
        }

        return {};
    }

    // 다른 클래스는 버린다(UE CreateInstanceFailResolverExpected — Release하지 않는다).
    auto matches = ViewModelSourceIsA(objects, model, definition.type);
    if (!matches || !matches.Value()) {
        Log::Warning(LogViewModelSources,
                     "The resolver of view model '{Name}' returned an object of another class "
                     "({Error})",
                     definition.name.View(),
                     ErrorCodeName(matches ? ErrorCode::TypeMismatch : matches.Error()));
        return {};
    }

    models.resolved_[index] = true;
    return model;
}

ObjectHandle ViewModelSourcePreparation::FromContext(ObjectRegistry& objects,
                                                     WidgetViewModels& models,
                                                     usize index) noexcept {
    const auto& definition = models.view_->definitions[index];
    const auto access = objects.OwnerAccess();
    auto outer = objects.GetOuter(access, models.owner_);
    ObjectHandle current = outer ? outer.Value() : ObjectHandle{};
    // 자기 자신은 건너뛰고 가장 가까운 조상 UserWidget부터 본다(UE GetParentSupplyingSourceClass).
    while (!current.IsNull()) {
        ObjectHandle parent;
        usize parentIndex = IndexNone;
        ObjectHandle source;
        {
            auto user = objects.Resolve<UserWidget>(access, current);
            if (!user && user.Error() != ErrorCode::TypeMismatch) {
                Log::Warning(LogViewModelSources,
                             "The view model '{Name}' could not read an ancestor widget ({Error})",
                             definition.name.View(), ErrorCodeName(user.Error()));
                return {};
            }

            if (user) {
                parent = user.Value().Get().Value()->FindExtension(
                    objects, GeneratedType<WidgetViewModels>::Id());
            }
        }

        if (!parent.IsNull()) {
            auto ancestor = objects.Resolve<WidgetViewModels>(access, parent);
            const WidgetViewModels* view = ancestor ? ancestor.Value().Get().Value() : nullptr;
            for (usize other = 0; view && view->view_ && other < view->view_->definitions.Size();
                 ++other) {
                const auto& candidate = view->view_->definitions[other];
                if (candidate.name.View() != definition.name.View()) {
                    continue;
                }

                auto candidateType = objects.Types().Acquire(candidate.type);
                if (candidateType && candidateType.Value().IsA(definition.type)) {
                    parentIndex = other;
                    source = view->sources_.View()[other];
                    break;
                }
            }
        }

        if (parentIndex != IndexNone) {
            // 조상이 소스를 바꾸면 알리도록 등록한다(조상이 아직 Construct 전이어도 — 준비 때
            // 온다).
            auto ancestor = objects.ResolveForWrite<WidgetViewModels>(access, parent);
            Result<void> joined =
                ancestor ? Result<void>::Success() : Result<void>::Failure(ancestor.Error());
            if (joined) {
                auto& children = ancestor.Value().Get().Value()->contextChildren_;
                bool known = false;
                for (const ObjectHandle child : children) {
                    known = known || child == models.Handle();
                }

                joined = known ? Result<void>::Success() : children.TryPushBack(models.Handle());
            }

            if (!joined) {
                Log::Warning(LogViewModelSources,
                             "The view model '{Name}' could not follow its ancestor source "
                             "({Error}); it keeps the current value",
                             definition.name.View(), ErrorCodeName(joined.Error()));
            } else {
                models.contextParents_[index] = parent;
                models.contextIndices_[index] = parentIndex;
            }

            return source;
        }

        auto next = objects.GetOuter(access, current);
        if (!next) {
            Log::Warning(LogViewModelSources,
                         "The view model '{Name}' could not walk to an ancestor widget ({Error})",
                         definition.name.View(), ErrorCodeName(next.Error()));
            return {};
        }

        current = next.Value();
    }

    Log::Warning(LogViewModelSources,
                 "The view model '{Name}' found no ancestor widget that provides it",
                 definition.name.View());
    return {};
}

} // namespace rocks::ui
