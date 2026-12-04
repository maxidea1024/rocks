#include "WidgetPropertyAccess.h"
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Binding/WidgetEventCatalog.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetTemplate{"UiWidget.Template"};

} // namespace

WidgetTemplate::WidgetTemplate(Allocator& allocator) noexcept
    : properties_(allocator), animations_(allocator), graph_(allocator), bindings_(allocator),
      events_(allocator) {
}

Result<RootRef<UserWidget>> WidgetTemplate::Instantiate(ObjectRegistry& objects, ObjectHandle outer,
                                                        StringView name,
                                                        const WidgetEventCatalog* events,
                                                        WidgetModelSource model) const noexcept {
    const auto access = objects.OwnerAccess();
    auto& allocator = objects.ObjectAllocator();
    ObjectGraphStage graph(allocator, objects, objects.Types(), access);
    ConstructionContext transaction(objects, access);
    auto owner = transaction.Create<UserWidget>(controller_.Id(), outer, name);
    if (!owner) {
        return Result<RootRef<UserWidget>>::Failure(owner.Error());
    }

    auto base = transaction.DescribeOuter(owner.Value());
    if (!base) {
        return Result<RootRef<UserWidget>>::Failure(base.Error());
    }

    ObjectGraphInput input{};
    input.bytes = graph_.View();
    input.hasBase = true;
    input.base = base.Value();
    auto loaded = graph.Validate(input);
    if (loaded) {
        loaded = graph.CreateObjects(transaction, owner.Value());
    }

    if (loaded) {
        loaded = graph.ApplyFields(transaction);
    }

    if (loaded) {
        loaded = graph.CheckRequired(transaction);
    }

    if (!loaded) {
        return Result<RootRef<UserWidget>>::Failure(loaded.Error());
    }

    auto user = transaction.GetForWrite<UserWidget>(owner.Value());
    if (!user) {
        return Result<RootRef<UserWidget>>::Failure(user.Error());
    }

    auto attached = transaction.SetReference(owner.Value(), user.Value()->tree_, graph.Nodes()[0]);
    if (!attached) {
        return Result<RootRef<UserWidget>>::Failure(attached.Error());
    }

    Array<ObjectHandle> clips(allocator);
    // 클립 stage는 Commit 뒤 BindEvents까지 산다(EventReflection ED21).
    Array<UniquePtr<ObjectGraphStage>> clipStages(allocator);
    if (!animations_.IsEmpty()) {
        for (const auto& bytes : animations_) {
            auto made = UniquePtr<ObjectGraphStage>::TryMake(allocator, allocator, objects,
                                                             objects.Types(), access);
            if (!made) {
                return Result<RootRef<UserWidget>>::Failure(made.Error());
            }

            ObjectGraphStage& clip = *made.Value();
            if (auto kept = clipStages.TryPushBack(Move(made.Value())); !kept) {
                return Result<RootRef<UserWidget>>::Failure(kept.Error());
            }

            input.bytes = bytes.View();
            auto restored = clip.Validate(input);
            if (restored) {
                restored = clip.CreateObjects(transaction, owner.Value());
            }

            if (restored) {
                restored = clip.ApplyFields(transaction);
            }

            if (restored) {
                restored = clip.CheckRequired(transaction);
            }

            if (!restored) {
                return Result<RootRef<UserWidget>>::Failure(restored.Error());
            }

            auto stored = clips.TryPushBack(clip.Nodes()[0]);
            if (!stored) {
                return Result<RootRef<UserWidget>>::Failure(stored.Error());
            }
        }

        auto attachedClips =
            transaction.AssignReferences(owner.Value(), user.Value()->animations_, clips.View());
        if (!attachedClips) {
            return Result<RootRef<UserWidget>>::Failure(attachedClips.Error());
        }
    }

    for (const auto& binding : bindings_) {
        // 다른 저장소에 등록된 스키마에서도 필드 ID로 다시 찾고, 실제 참조 기록은 생성된 thunk에
        // 맡긴다.
        auto type = objects.Types().Acquire(binding.declaringType);
        if (!type) {
            return Result<RootRef<UserWidget>>::Failure(type.Error());
        }

        const auto index = type.Value().FieldIndex(binding.field);
        const auto* ops = index == TypeLease::NoField ? nullptr : type.Value().FieldOps(index);
        if (!ops || !ops->writeStaged) {
            return Result<RootRef<UserWidget>>::Failure(ErrorCode::NotFound);
        }

        const auto& schema = type.Value().Schema().fields[index];
        if (schema.value.kind != ValueKind::ObjectReference) {
            return Result<RootRef<UserWidget>>::Failure(ErrorCode::TypeMismatch);
        }

        FieldValue value(allocator);
        value.kind = ValueKind::ObjectReference;
        if (binding.nodeIndex != IndexNone) {
            value.reference =
                binding.animation ? clips[binding.nodeIndex] : graph.Nodes()[binding.nodeIndex];
        }

        auto written = ops->WriteStaged(transaction, owner.Value(), value);
        if (!written) {
            return Result<RootRef<UserWidget>>::Failure(written.Error());
        }
    }

    for (const auto& event : events_) {
        if (!events) {
            return Result<RootRef<UserWidget>>::Failure(ErrorCode::NotReady);
        }

        // 대상 모듈의 등록표에서 다시 검사하고 트리를 공개하기 전에 결합한다.
        auto connected =
            events->Connect(transaction, objects, graph.Nodes()[event.nodeIndex], event.senderType,
                            owner.Value(), controller_.Id(), event.bindings.View());
        if (!connected) {
            return Result<RootRef<UserWidget>>::Failure(connected.Error());
        }
    }

    auto bound = ConnectViewModel(objects, transaction, owner.Value(), *user.Value(), graph.Nodes(),
                                  Move(model));
    if (!bound) {
        return Result<RootRef<UserWidget>>::Failure(bound.Error());
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<RootRef<UserWidget>>::Failure(root.Error());
    }

    // 모델·위젯 필드 통지 구독은 게시된 객체에만 건다(40.3절 — 생성 중에는 연결만 쌓았다).
    {
        auto published = objects.ResolveForWrite<UserWidget>(access, root.Value().Handle());
        if (!published) {
            return Result<RootRef<UserWidget>>::Failure(published.Error());
        }

        auto screen = published.Value().Get();
        if (!screen) {
            return Result<RootRef<UserWidget>>::Failure(screen.Error());
        }

        if (screen.Value()->modelConnections_) {
            auto activated = screen.Value()->modelConnections_->Activate();
            if (!activated) {
                // 게시된 화면을 연결 없이 남기지 않는다 — 파괴를 요청하고 실패를 돌려준다.
                if (auto destroyed = objects.RequestDestroy(access, root.Value().Handle());
                    !destroyed) {
                    Log::Warning(LogWidgetTemplate,
                                 "A screen that failed to connect its bindings could not be "
                                 "destroyed: {Error}",
                                 ErrorCodeName(destroyed.Error()));
                }

                return Result<RootRef<UserWidget>>::Failure(activated.Error());
            }
        }
    }

    // 게시된 객체에 저장된 이벤트 바인딩을 다시 만든다(EventReflection ED21 — 만들지 못한 바인딩은
    // 진단만 내고 실패가 아니다).
    (void)graph.BindEvents();
    for (const auto& clip : clipStages) {
        (void)clip->BindEvents();
    }

    return objects.TryPin<UserWidget>(access, root.Value().Handle());
}

Result<void> WidgetTemplate::ConnectViewModel(ObjectRegistry& objects, ConstructionContext& stage,
                                              ObjectHandle owner, UserWidget& screen,
                                              Span<const ObjectHandle> nodes,
                                              WidgetModelSource model) const noexcept {
    if (properties_.IsEmpty()) {
        return Result<void>::Success();
    }

    const bool external = viewModelType_ != TypeId{};
    if (external != !model.object.IsNull()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const auto access = objects.OwnerAccess();
    auto& allocator = objects.ObjectAllocator();
    const ObjectHandle handle = external ? model.object : owner;
    const PathTarget origin = external ? PathTarget(handle) : PathTarget::Staged(stage, handle);
    auto type =
        external ? objects.AcquireType(access, handle) : objects.Types().Acquire(controller_.Id());
    if (!type || (external && !type.Value().IsA(viewModelType_))) {
        return Result<void>::Failure(type ? ErrorCode::TypeMismatch : type.Error());
    }

    auto pinned = stage.SetReference(owner, screen.viewModel_, handle);
    if (!pinned) {
        return pinned;
    }

    for (const auto& connection : properties_) {
        auto destination = objects.Types().Acquire(connection.targetType);
        if (!destination) {
            return Result<void>::Failure(destination.Error());
        }

        auto accessor =
            ValidateWidgetPropertyBinding(type.Value(), destination.Value(), connection.binding);
        if (!accessor) {
            return Result<void>::Failure(accessor.Error());
        }

        FieldValue value(allocator);
        const PathStep step{connection.binding.sourceField};
        auto read = PathRead(objects, access, origin, PropertyPath{{&step, 1}}, value);
        if (!read) {
            return read;
        }

        const auto target = nodes[connection.nodeIndex];
        auto applied = accessor.Value().apply(stage, target, value, allocator);
        if (!applied) {
            return applied;
        }

        if (connection.binding.once) {
            continue;
        }

        if (!screen.modelConnections_) {
            // 통지는 모델·위젯 객체의 Notify 필드 구독이다(40.3절 — 모델 종류와 무관).
            auto links = SharedPtr<WidgetModelConnections>::TryMake(allocator, allocator, objects);
            if (!links) {
                return Result<void>::Failure(links.Error());
            }

            screen.modelConnections_ = Move(links.Value());
        }

        Result<void> linked = Result<void>::Success();
        if (connection.binding.twoWay) {
            WidgetFieldBindings::Setter reverse;
            if (type.Value().IsNativeA(NativeTypeKey<Widget>())) {
                auto sourceProperty = ResolveWidgetProperty(type.Value(), step.fieldId);
                if (!sourceProperty) {
                    return Result<void>::Failure(sourceProperty.Error());
                }

                reverse = sourceProperty.Value().live();
            }

            linked = screen.modelConnections_->AddTwoWay(handle, step.fieldId, target,
                                                         connection.binding.targetField,
                                                         accessor.Value().live(), Move(reverse));
        } else {
            linked = screen.modelConnections_->Add(handle, step.fieldId, target,
                                                   accessor.Value().live());
        }

        if (!linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
