#include <UiWidget/Core/WidgetTemplate.h>
#include "../Animation/WidgetAnimationEventFunctions.h"
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Binding/WidgetEventCatalog.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Extensions/UserWidgetExtension.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetTemplate{"UiWidget.Template"};

} // namespace

WidgetTemplate::WidgetTemplate(Allocator& allocator) noexcept
    : animations_(allocator), graph_(allocator), bindings_(allocator), events_(allocator),
      animationEvents_(allocator), extensions_(allocator), entryAssets_(allocator),
      styleSheets_(allocator) {
}

bool WidgetTemplate::HasUnresolvedAssets() const noexcept {
    for (const auto& entry : entryAssets_) {
        if (!entry.resolved) {
            return true;
        }
    }

    for (const auto& sheet : styleSheets_) {
        if (!sheet.resolved) {
            return true;
        }
    }

    return false;
}

const WidgetEventCatalog* WidgetTemplate::CompiledEventCatalog() const noexcept {
    return eventCatalog_;
}

Result<ViewModelCreation> WidgetTemplate::FindViewModelCreation(StringView name) const noexcept {
    for (const auto& extension : extensions_) {
        // NotFound만 다음 확장으로 넘기고 다른 오류는 그대로 돌려준다(조용한 대체 금지).
        if (auto found = extension->FindViewModelCreation(name);
            found || found.Error() != ErrorCode::NotFound) {
            return found;
        }
    }

    return Result<ViewModelCreation>::Failure(ErrorCode::NotFound);
}

Result<TypeId> WidgetTemplate::FindViewModelType(StringView name) const noexcept {
    for (const auto& extension : extensions_) {
        // NotFound만 다음 확장으로 넘기고 다른 오류는 그대로 돌려준다(조용한 대체 금지).
        if (auto found = extension->FindViewModelType(name);
            found || found.Error() != ErrorCode::NotFound) {
            return found;
        }
    }

    return Result<TypeId>::Failure(ErrorCode::NotFound);
}

Result<Span<const TypeId>> WidgetTemplate::FindListItemTypes(usize node) const noexcept {
    for (const auto& extension : extensions_) {
        // NotFound만 다음 확장으로 넘기고 다른 오류는 그대로 돌려준다(조용한 대체 금지).
        if (auto found = extension->FindListItemTypes(node);
            found || found.Error() != ErrorCode::NotFound) {
            return found;
        }
    }

    return Result<Span<const TypeId>>::Failure(ErrorCode::NotFound);
}

Result<RootRef<UserWidget>>
WidgetTemplate::Instantiate(ObjectRegistry& objects, ObjectHandle outer, StringView name,
                            const WidgetEventCatalog* events) const noexcept {
    // 함께 쓰는 에셋은 라이브러리가 푼다 — 엔트리 없는 목록이나 스타일 없는 글자를 조용히 만들지
    // 않는다(53.7.3절 2항·53.9.2절 3항).
    if (HasUnresolvedAssets()) {
        Log::Error(LogWidgetTemplate,
                   "The widget template has assets that are not resolved; compile it through "
                   "WidgetTemplateLibrary ({Entries} list entries, {Sheets} style sheets)",
                   entryAssets_.Size(), styleSheets_.Size());
        return Result<RootRef<UserWidget>>::Failure(ErrorCode::NotReady);
    }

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

        // 대상 모듈의 등록 테이블에서 다시 검사하고 트리를 공개하기 전에 결합한다.
        auto connected =
            events->Connect(transaction, objects, graph.Nodes()[event.nodeIndex], event.senderType,
                            owner.Value(), controller_.Id(), event.bindings.View());
        if (!connected) {
            return Result<RootRef<UserWidget>>::Failure(connected.Error());
        }
    }

    if (!extensions_.IsEmpty()) {
        // 확장 객체는 트리 노드를 handle로 받아 같은 트랜잭션에서 만든다(53.5.1절 1항).
        Array<ObjectHandle> instances(allocator);
        for (const auto& extension : extensions_) {
            auto made = extension->CreateInstance(transaction, owner.Value(), graph.Nodes());
            if (!made) {
                return Result<RootRef<UserWidget>>::Failure(made.Error());
            }

            if (made.Value().IsNull()) {
                continue;
            }

            if (auto kept = instances.TryPushBack(made.Value()); !kept) {
                return Result<RootRef<UserWidget>>::Failure(kept.Error());
            }
        }

        auto attachedExtensions = transaction.AssignReferences(
            owner.Value(), user.Value()->extensions_, instances.View());
        if (!attachedExtensions) {
            return Result<RootRef<UserWidget>>::Failure(attachedExtensions.Error());
        }
    }

    // 엔트리 template은 목록 Widget을 공개하기 전에 싣는다(같은 트랜잭션).
    for (const auto& entry : entryAssets_) {
        auto list = transaction.GetForWrite<ListViewWidget>(graph.Nodes()[entry.nodeIndex]);
        if (!list) {
            return Result<RootRef<UserWidget>>::Failure(list.Error());
        }

        if (auto set = list.Value()->SetEntryTemplate(entry.resolved); !set) {
            return Result<RootRef<UserWidget>>::Failure(set.Error());
        }
    }

    // 스타일 시트도 공개하기 전에 싣는다(첫 화면부터 시트로 그린다).
    for (const auto& sheet : styleSheets_) {
        auto rich = transaction.GetForWrite<RichTextBlockWidget>(graph.Nodes()[sheet.nodeIndex]);
        if (!rich) {
            return Result<RootRef<UserWidget>>::Failure(rich.Error());
        }

        if (auto set = rich.Value()->SetStyleSheet(sheet.resolved); !set) {
            return Result<RootRef<UserWidget>>::Failure(set.Error());
        }
    }

    auto root = transaction.Commit();
    if (!root) {
        return Result<RootRef<UserWidget>>::Failure(root.Error());
    }

    // 게시된 객체에 저장된 이벤트 바인딩을 다시 만든다(EventReflection ED21 — 만들지 못한 바인딩은
    // 진단만 내고 실패가 아니다).
    (void)graph.BindEvents();
    for (const auto& clip : clipStages) {
        (void)clip->BindEvents();
    }

    auto pinned = objects.TryPin<UserWidget>(access, root.Value().Handle());
    if (!pinned || animationEvents_.IsEmpty()) {
        return pinned;
    }

    // 애니메이션 사건 결합은 controller 함수를 부르는 UserWidget 결합으로 등록한다(53.6.3절 3항 —
    // 등록 실패는 인스턴스 생성 실패이고, 반쯤 결합된 인스턴스는 남기지 않고 파괴를 요청한다).
    ErrorCode failure = ErrorCode::None;
    {
        auto screen = objects.ResolveForWrite<UserWidget>(access, root.Value().Handle());
        if (!screen) {
            failure = screen.Error();
        } else {
            for (const auto& binding : animationEvents_) {
                auto callback = MakeWidgetAnimationEventCallback(objects, root.Value().Handle(),
                                                                 binding.function);
                auto bound = screen.Value().Get().Value()->BindToAnimationEvent(
                    objects, binding.animation, binding.event, Move(callback), binding.userTag);
                if (!bound) {
                    failure = bound.Error();
                    break;
                }
            }
        }
    }

    if (failure != ErrorCode::None) {
        (void)objects.RequestDestroy(access, root.Value().Handle());
        return Result<RootRef<UserWidget>>::Failure(failure);
    }

    return pinned;
}

} // namespace rocks::ui
