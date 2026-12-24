#include <UiWidget/Core/WidgetAsset.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include "../Animation/WidgetAnimationEventFunctions.h"
#include "../Animation/WidgetAnimationProperties.h"
#include <Core/Text/NamePool.h>
#include <UiWidget/Animation/WidgetAnimation.generated.h>
#include <UiWidget/Binding/WidgetEventCatalog.h>

#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <UiWidget/Core/NamedSlotWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Extensions/WidgetAssetExtension.generated.h>

#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>

namespace rocks::ui {

WidgetAsset::WidgetAsset(Allocator& allocator) noexcept
    : animations_(allocator), controller_(ClassRef<UserWidget>::Of<UserWidget>()),
      bindings_(allocator), eventBindings_(allocator), animationEventBindings_(allocator),
      extensions_(allocator) {
}

Result<void> WidgetAsset::Initialize(ObjectRegistry& objects) noexcept {
    if (!tree_.Handle().IsNull()) {
        return Result<void>::Success();
    }

    const auto access = objects.OwnerAccess();
    auto tree = objects.NewObject<WidgetTree>(access, GeneratedType<WidgetTree>::Id(), Handle(),
                                              "WidgetTree");
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    return objects.SetReference(access, Handle(), tree_, tree.Value().Handle());
}

ObjectHandle WidgetAsset::Tree() const noexcept {
    return tree_.Handle();
}

Result<void> WidgetAsset::SetParentAsset(ObjectRegistry& objects, ObjectHandle parent) noexcept {
    if (parent == Handle() && !parent.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return objects.SetReference(objects.OwnerAccess(), Handle(), parent_, parent);
}

ObjectHandle WidgetAsset::ParentAsset() const noexcept {
    return parent_.Handle();
}

void WidgetAsset::SetController(ClassRef<UserWidget> controller) noexcept {
    controller_ = controller;
}

Result<void> WidgetAsset::AddBinding(WidgetBinding binding) noexcept {
    if (binding.field == Guid{} || binding.widget == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& old : bindings_) {
        if (old.field == binding.field) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return bindings_.TryPushBack(binding);
}

Result<void> WidgetAsset::AddEventBinding(WidgetEventBinding binding) noexcept {
    if (binding.widget == Guid{} || binding.eventId == Guid{} || binding.methodId == Guid{} ||
        binding.signature == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& prior : eventBindings_) {
        if (binding.widget == prior.widget && binding.eventId == prior.eventId &&
            binding.methodId == prior.methodId) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return eventBindings_.TryPushBack(binding);
}

Result<void> WidgetAsset::AddAnimationEventBinding(WidgetAnimationEventBinding binding) noexcept {
    if (binding.animation == Guid{} || binding.function == Guid{} ||
        binding.event > WidgetAnimationEvent::Finished) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return animationEventBindings_.TryPushBack(binding);
}

Span<const WidgetAnimationEventBinding> WidgetAsset::AnimationEventBindings() const noexcept {
    return animationEventBindings_.View();
}

namespace {

// 속성 트랙(여백·색)의 속성이 값 객체 형식 owner(slot 트랙이면 대상의 slot 형식 — 없으면 빈 ID)의
// 테이블에 있고 종류가 맞는지 본다(53.6.2절 4항 — RUI1018). 오류: 없음 NotFound, 종류 다름
// TypeMismatch, 이름을 읽지 못함은 그 오류.
Result<void> CheckAnimationProperty(ObjectRegistry& source, const WidgetAnimationTrack& track,
                                    TypeId owner) noexcept {
    if (owner == TypeId{}) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    NamePool* names = source.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto name = names->Acquire(track.parameter);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto type = source.Types().Acquire(owner);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    auto found = FindWidgetAnimationProperty(type.Value(), track.slot, name.Value().View());
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const bool margin = found.Value().kind == WidgetAnimationPropertyKind::Margin;
    if (margin != IsMarginChannel(static_cast<WidgetAnimationChannel>(track.channel))) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<void>::Success();
}

// 실패 원인을 diagnostic에 쓰고 error로 실패한다.
Result<WidgetTemplate> CompileFail(WidgetCompileDiagnostic* diagnostic,
                                   WidgetCompileDiagnosticCode code, ErrorCode error,
                                   Guid widget = {}, Guid field = {},
                                   StringView slot = {}) noexcept {
    if (diagnostic != nullptr) {
        diagnostic->code =
            error == ErrorCode::OutOfMemory ? WidgetCompileDiagnosticCode::None : code;
        diagnostic->widget = widget;
        diagnostic->field = field;
        diagnostic->slot.Clear();
        diagnostic->entryCode = WidgetCompileDiagnosticCode::None;
        (void)diagnostic->slot.TryAssign(slot);
    }

    return Result<WidgetTemplate>::Failure(error);
}

// 파생 Compile의 임시 Registry 문맥이다(병합한 트리를 짓는 동안만 산다).
constexpr ContextId WidgetMergeContext{0x5747543452474d31ull, 1};

// 사슬 에셋 하나에서 읽어 둔 값이다(두 Registry를 오가므로 빌림 없이 값으로 옮긴다).
struct ChainAsset {
    explicit ChainAsset(Allocator& allocator) noexcept
        : animations(allocator), bindings(allocator), events(allocator), animationEvents(allocator),
          extensions(allocator), slots(allocator), slotNames(allocator) {
    }

    ChainAsset(ChainAsset&&) noexcept = default;
    ChainAsset& operator=(ChainAsset&&) noexcept = default;

    ObjectHandle asset;
    ObjectHandle tree;
    bool hasRoot = false;
    ClassRef<UserWidget> controller;
    Array<ObjectHandle> animations;
    Array<WidgetBinding> bindings;
    Array<WidgetEventBinding> events;
    // 애니메이션 사건 결합이다(53.6.3절 3항 — 사슬 위에서 아래 순서).
    Array<WidgetAnimationEventBinding> animationEvents;
    // 확장 자료다(에셋 Registry의 handle — 53.5.1절 1항).
    Array<ObjectHandle> extensions;
    // 이름 있는 slot 내용(저장 순서)과 그 이름이다.
    Array<ObjectHandle> slots;
    Array<String> slotNames;
};

// 저장해 둔 그래프 하나를 transaction에 복원한다(base가 기준 Outer). 복원한 노드는 stage에 있다.
Result<void> RestoreGraph(ObjectGraphStage& stage, ConstructionContext& transaction,
                          Span<const uint8> bytes, ObjectHandle base) noexcept {
    auto outer = transaction.DescribeOuter(base);
    if (!outer) {
        return Result<void>::Failure(outer.Error());
    }

    ObjectGraphInput input{};
    input.bytes = bytes;
    input.hasBase = true;
    input.base = outer.Value();
    auto loaded = stage.Validate(input);
    if (loaded) {
        loaded = stage.CreateObjects(transaction, base);
    }

    if (loaded) {
        loaded = stage.ApplyFields(transaction);
    }

    if (loaded) {
        loaded = stage.CheckRequired(transaction);
    }

    return loaded;
}

} // namespace

struct WidgetCompileSource {
    explicit WidgetCompileSource(Allocator& allocator) noexcept
        : animations(allocator), bindings(allocator), events(allocator), animationEvents(allocator),
          extensions(allocator) {
    }

    struct Clip {
        ObjectHandle clip;
        ObjectHandle owner;
    };

    struct Field {
        WidgetBinding binding;
        ClassRef<UserWidget> controller;
    };

    // 트리가 사는 Registry(파생이면 병합 임시 Registry)와 트리, 트리의 Outer여야 하는 객체다.
    ObjectRegistry* treeObjects = nullptr;
    ObjectHandle tree;
    ObjectHandle treeOwner;
    ClassRef<UserWidget> controller;
    Array<Clip> animations;
    Array<Field> bindings;
    Array<WidgetEventBinding> events;
    // 애니메이션 사건 결합이다(53.6.3절 3항 — 사슬 위에서 아래 순서).
    Array<WidgetAnimationEventBinding> animationEvents;
    // 사슬 위(부모)에서 아래 순서의 확장 자료 handle이다(source Registry — 53.5.1절 1항).
    Array<ObjectHandle> extensions;
};

StringView WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode code) noexcept {
    switch (code) {
    case WidgetCompileDiagnosticCode::None:
        return "None";
    case WidgetCompileDiagnosticCode::BindingTargetMissing:
        return "BindingTargetMissing";
    case WidgetCompileDiagnosticCode::BindingFieldMissing:
        return "BindingFieldMissing";
    case WidgetCompileDiagnosticCode::BindingTypeMismatch:
        return "BindingTypeMismatch";
    case WidgetCompileDiagnosticCode::AnimationTargetMissing:
        return "AnimationTargetMissing";
    case WidgetCompileDiagnosticCode::NamedSlotMissing:
        return "NamedSlotMissing";
    case WidgetCompileDiagnosticCode::NamedSlotConflict:
        return "NamedSlotConflict";
    case WidgetCompileDiagnosticCode::DuplicateStableId:
        return "DuplicateStableId";
    case WidgetCompileDiagnosticCode::DuplicateWidgetName:
        return "DuplicateWidgetName";
    case WidgetCompileDiagnosticCode::NavigationTargetMissing:
        return "NavigationTargetMissing";
    case WidgetCompileDiagnosticCode::ParentChainInvalid:
        return "ParentChainInvalid";
    case WidgetCompileDiagnosticCode::ControllerMismatch:
        return "ControllerMismatch";
    case WidgetCompileDiagnosticCode::BindingInvalid:
        return "BindingInvalid";
    case WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid:
        return "ViewModelDefinitionInvalid";
    case WidgetCompileDiagnosticCode::ViewModelSourceMissing:
        return "ViewModelSourceMissing";
    case WidgetCompileDiagnosticCode::ViewModelNotifyMissing:
        return "ViewModelNotifyMissing";
    case WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid:
        return "ViewModelBindingModeInvalid";
    case WidgetCompileDiagnosticCode::ViewModelConversionInvalid:
        return "ViewModelConversionInvalid";
    case WidgetCompileDiagnosticCode::AnimationPropertyInvalid:
        return "AnimationPropertyInvalid";
    case WidgetCompileDiagnosticCode::AnimationEventInvalid:
        return "AnimationEventInvalid";
    case WidgetCompileDiagnosticCode::ListEntryInvalid:
        return "ListEntryInvalid";
    case WidgetCompileDiagnosticCode::ListEntryViewModelInvalid:
        return "ListEntryViewModelInvalid";
    case WidgetCompileDiagnosticCode::TextStyleSheetInvalid:
        return "TextStyleSheetInvalid";
    }

    return "Unknown";
}

Result<WidgetTemplate> WidgetAsset::Compile(ObjectRegistry& source, Allocator& allocator,
                                            const WidgetEventCatalog* events,
                                            WidgetCompileDiagnostic* diagnostic) const noexcept {
    if (!parent_.Handle().IsNull()) {
        return CompileDerived(source, allocator, events, diagnostic);
    }

    WidgetCompileSource parts(allocator);
    parts.treeObjects = &source;
    parts.tree = tree_.Handle();
    parts.treeOwner = Handle();
    parts.controller = controller_;
    for (const ObjectHandle clip : animations_.View()) {
        if (auto added = parts.animations.TryPushBack({clip, Handle()}); !added) {
            return Result<WidgetTemplate>::Failure(added.Error());
        }
    }

    for (const auto& binding : bindings_) {
        if (auto added = parts.bindings.TryPushBack({binding, controller_}); !added) {
            return Result<WidgetTemplate>::Failure(added.Error());
        }
    }

    for (const auto& binding : eventBindings_) {
        if (auto added = parts.events.TryPushBack(binding); !added) {
            return Result<WidgetTemplate>::Failure(added.Error());
        }
    }

    if (auto added = parts.animationEvents.TryAppend(animationEventBindings_.View()); !added) {
        return Result<WidgetTemplate>::Failure(added.Error());
    }

    if (auto added = parts.extensions.TryAppend(extensions_.View()); !added) {
        return Result<WidgetTemplate>::Failure(added.Error());
    }

    return CompileFrom(source, parts, allocator, events, diagnostic);
}

Result<WidgetTemplate>
WidgetAsset::CompileDerived(ObjectRegistry& source, Allocator& allocator,
                            const WidgetEventCatalog* events,
                            WidgetCompileDiagnostic* diagnostic) const noexcept {
    const auto access = source.OwnerAccess();
    // 사슬을 읽는다(자기부터 부모 쪽 — chain[0]이 자기).
    Array<ChainAsset> chain(allocator);
    // 사슬 트리들의 안정 ID다(병합 전에 겹침을 잡는다 — 붙여 넣은 Widget은 이름도 같아 병합
    // Registry가 이름 충돌로 먼저 막으므로 ID를 먼저 본다).
    HashMap<Guid, usize> chainIds(allocator);
    for (ObjectHandle next = Handle(); !next.IsNull();) {
        for (const ChainAsset& seen : chain) {
            if (seen.asset == next) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ParentChainInvalid,
                                   ErrorCode::InvalidArgument);
            }
        }

        if (chain.Size() == MaxWidgetAssetChain) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ParentChainInvalid,
                               ErrorCode::CapacityExceeded);
        }

        // 자기는 부른 쪽이 빌려 두었을 수 있다(쓰기 빌림 중 Compile) — 다시 빌리지 않는다.
        auto borrowed = next == Handle() ? Result<Borrow<WidgetAsset>>::Failure(ErrorCode::NotFound)
                                         : source.Resolve<WidgetAsset>(access, next);
        if (next != Handle() && !borrowed) {
            return Result<WidgetTemplate>::Failure(borrowed.Error());
        }

        const WidgetAsset& asset = next == Handle() ? *this : *borrowed.Value().Get().Value();
        ChainAsset entry(allocator);
        entry.asset = next;
        entry.tree = asset.tree_.Handle();
        entry.controller = asset.controller_;
        auto copied = entry.animations.TryAppend(asset.animations_.View());
        if (copied) {
            copied = entry.extensions.TryAppend(asset.extensions_.View());
        }

        for (usize index = 0; copied && index < asset.bindings_.Size(); ++index) {
            copied = entry.bindings.TryPushBack(asset.bindings_[index]);
        }

        for (usize index = 0; copied && index < asset.eventBindings_.Size(); ++index) {
            copied = entry.events.TryPushBack(asset.eventBindings_[index]);
        }

        if (copied) {
            copied = entry.animationEvents.TryAppend(asset.animationEventBindings_.View());
        }

        if (!copied) {
            return Result<WidgetTemplate>::Failure(copied.Error());
        }

        if (!entry.tree.IsNull()) {
            auto outer = source.GetOuter(access, entry.tree);
            if (!outer || outer.Value() != next) {
                return Result<WidgetTemplate>::Failure(outer ? ErrorCode::WrongContext
                                                             : outer.Error());
            }

            auto tree = source.Resolve<WidgetTree>(access, entry.tree);
            if (!tree) {
                return Result<WidgetTemplate>::Failure(tree.Error());
            }

            const WidgetTree& widgets = *tree.Value().Get().Value();
            entry.hasRoot = !widgets.RootWidget().IsNull();
            auto indexed = widgets.IndexWidgets(source);
            if (!indexed) {
                return CompileFail(diagnostic,
                                   indexed.Error() == ErrorCode::AlreadyExists
                                       ? WidgetCompileDiagnosticCode::DuplicateStableId
                                       : WidgetCompileDiagnosticCode::None,
                                   indexed.Error());
            }

            for (const auto& item : indexed.Value()) {
                auto inserted = chainIds.Insert(item.key, chain.Size());
                if (!inserted || inserted.Value() != InsertOutcome::Inserted) {
                    return CompileFail(diagnostic, WidgetCompileDiagnosticCode::DuplicateStableId,
                                       inserted ? ErrorCode::AlreadyExists : inserted.Error(),
                                       item.key);
                }
            }
            const auto& bound = widgets.NamedSlotBindings();
            for (usize index = 0; index < bound.Size(); ++index) {
                String name(allocator);
                auto kept = name.TryAssign(bound[index].slotName.View());
                if (kept) {
                    kept = entry.slots.TryPushBack(bound[index].content.Handle());
                }

                if (kept) {
                    kept = entry.slotNames.TryPushBack(Move(name));
                }

                if (!kept) {
                    return Result<WidgetTemplate>::Failure(kept.Error());
                }
            }
        }

        next = asset.parent_.Handle();
        if (auto kept = chain.TryPushBack(Move(entry)); !kept) {
            return Result<WidgetTemplate>::Failure(kept.Error());
        }
    }

    // 트리 주인은 자기부터 올라가며 처음 root 있는 에셋이다. 그 위에 root가 또 있으면 거절한다(UE는
    // 위 트리를 버린다 — 조용히 버리지 않는다).
    usize owner = chain.Size();
    for (usize index = 0; index < chain.Size(); ++index) {
        if (!chain[index].hasRoot) {
            continue;
        }

        if (owner != chain.Size()) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ParentChainInvalid,
                               ErrorCode::InvalidArgument);
        }

        owner = index;
    }

    // 자기 컨트롤러는 사슬의 모든 컨트롤러의 파생이다.
    auto controller = controller_.Resolve(source.Types());
    if (!controller) {
        return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ControllerMismatch,
                           controller.Error());
    }

    for (const ChainAsset& entry : chain) {
        if (!controller.Value().IsA(entry.controller.Id())) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ControllerMismatch,
                               ErrorCode::TypeMismatch);
        }
    }

    // 원본 그래프를 저장한다(원본 Registry 범위): 주인 트리, 사슬 위에서 아래 순서의 slot 내용.
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Include;
    options.writeNodeTable = true;
    struct SavedSlot {
        Array<uint8> bytes;
        StringView name;
    };
    Array<uint8> ownerBytes(allocator);
    Array<SavedSlot> slotGraphs(allocator);
    if (owner != chain.Size()) {
        const ObjectHandle tree = chain[owner].tree;
        auto saved = SaveObjectGraphSet(allocator, source, access, {&tree, 1}, options);
        if (!saved) {
            return Result<WidgetTemplate>::Failure(saved.Error());
        }

        ownerBytes = saved.Value().TakeBytes();
    }

    for (usize level = chain.Size(); level > 0; --level) {
        // 주인 트리의 slot 내용은 주인 그래프에 들어 있다(복원한 트리의 항목으로 넣는다).
        if (level - 1 == owner) {
            continue;
        }

        const ChainAsset& entry = chain[level - 1];
        for (usize index = 0; index < entry.slots.Size(); ++index) {
            const ObjectHandle content = entry.slots[index];
            auto saved = SaveObjectGraphSet(allocator, source, access, {&content, 1}, options);
            if (!saved) {
                return Result<WidgetTemplate>::Failure(saved.Error());
            }

            auto kept =
                slotGraphs.TryPushBack({saved.Value().TakeBytes(), entry.slotNames[index].View()});
            if (!kept) {
                return Result<WidgetTemplate>::Failure(kept.Error());
            }
        }
    }

    // 병합한 트리를 임시 Registry에 짓는다: 주인 트리를 복원하고 slot 내용을 같은 이름의
    // NamedSlotWidget에 넣는다(넣을 수 없는 것이 남을 때까지 되풀이 — 내용 안의 slot도 받는다).
    ObjectRegistry merged(allocator, source.Types(), WidgetMergeContext);
    const auto mergedAccess = merged.OwnerAccess();
    RootRef<WidgetAsset> holder;
    ObjectHandle mergedTree;
    Array<ObjectHandle> slotRoots(allocator);
    {
        ObjectAccessScope scope(mergedAccess);
        ConstructionContext transaction(merged, mergedAccess);
        auto made = transaction.Create<WidgetAsset>(GeneratedType<WidgetAsset>::Id(), {},
                                                    "MergedWidgetAsset");
        if (!made) {
            return Result<WidgetTemplate>::Failure(made.Error());
        }

        ObjectGraphStage ownerStage(allocator, merged, merged.Types(), mergedAccess);
        if (owner != chain.Size()) {
            if (auto restored =
                    RestoreGraph(ownerStage, transaction, ownerBytes.View(), made.Value());
                !restored) {
                return Result<WidgetTemplate>::Failure(restored.Error());
            }

            mergedTree = ownerStage.Nodes()[0];
        } else {
            auto tree = transaction.Create<WidgetTree>(GeneratedType<WidgetTree>::Id(),
                                                       made.Value(), "WidgetTree");
            if (!tree) {
                return Result<WidgetTemplate>::Failure(tree.Error());
            }

            mergedTree = tree.Value();
        }

        Array<UniquePtr<ObjectGraphStage>> slotStages(allocator);
        for (const SavedSlot& slot : slotGraphs) {
            auto stage = UniquePtr<ObjectGraphStage>::TryMake(allocator, allocator, merged,
                                                              merged.Types(), mergedAccess);
            if (!stage) {
                return Result<WidgetTemplate>::Failure(stage.Error());
            }

            if (auto restored =
                    RestoreGraph(*stage.Value(), transaction, slot.bytes.View(), mergedTree);
                !restored) {
                // 병합 트리에 같은 이름의 Widget이 이미 있다(이름은 트리 안에서 유일하다).
                return CompileFail(diagnostic,
                                   restored.Error() == ErrorCode::AlreadyExists
                                       ? WidgetCompileDiagnosticCode::DuplicateWidgetName
                                       : WidgetCompileDiagnosticCode::None,
                                   restored.Error(), {}, {}, slot.name);
            }

            auto kept = slotRoots.TryPushBack(stage.Value()->Nodes()[0]);
            if (kept) {
                kept = slotStages.TryPushBack(Move(stage.Value()));
            }

            if (!kept) {
                return Result<WidgetTemplate>::Failure(kept.Error());
            }
        }

        auto committed = transaction.Commit();
        if (!committed) {
            return Result<WidgetTemplate>::Failure(committed.Error());
        }

        auto pinned = merged.TryPin<WidgetAsset>(mergedAccess, made.Value());
        if (!pinned) {
            return Result<WidgetTemplate>::Failure(pinned.Error());
        }

        holder = Move(pinned.Value());
    }

    {
        ObjectAccessScope scope(mergedAccess);
        // 넣을 내용 목록: 주인 트리의 slot 내용(복원한 트리의 항목 — 항목은 지워 내용이 한 번만
        // 방문되게 한다), 그다음 다른 에셋의 내용(사슬 위에서 아래).
        Array<String> ownerNames(allocator);
        Array<ObjectHandle> ownerRoots(allocator);
        {
            auto tree = merged.ResolveForWrite<WidgetTree>(mergedAccess, mergedTree);
            if (!tree) {
                return Result<WidgetTemplate>::Failure(tree.Error());
            }

            WidgetTree& widgets = *tree.Value().Get().Value();
            const auto& bound = widgets.NamedSlotBindings();
            for (usize index = 0; index < bound.Size(); ++index) {
                String name(allocator);
                auto kept = name.TryAssign(bound[index].slotName.View());
                if (kept) {
                    kept = ownerRoots.TryPushBack(bound[index].content.Handle());
                }

                if (kept) {
                    kept = ownerNames.TryPushBack(Move(name));
                }

                if (!kept) {
                    return Result<WidgetTemplate>::Failure(kept.Error());
                }
            }

            for (const String& name : ownerNames) {
                if (auto cleared = widgets.SetNamedSlotContent(merged, name.View(), {}); !cleared) {
                    return Result<WidgetTemplate>::Failure(cleared.Error());
                }
            }
        }

        Array<ObjectHandle> roots(allocator);
        Array<StringView> names(allocator);
        Result<void> listed = roots.TryAppend(ownerRoots.View());
        for (usize index = 0; listed && index < ownerNames.Size(); ++index) {
            listed = names.TryPushBack(ownerNames[index].View());
        }

        if (listed) {
            listed = roots.TryAppend(slotRoots.View());
        }

        for (usize index = 0; listed && index < slotGraphs.Size(); ++index) {
            listed = names.TryPushBack(slotGraphs[index].name);
        }

        if (!listed) {
            return Result<WidgetTemplate>::Failure(listed.Error());
        }

        Array<bool> placed(allocator);
        if (auto sized = placed.TryResize(roots.Size()); !sized) {
            return Result<WidgetTemplate>::Failure(sized.Error());
        }

        for (bool progress = true; progress;) {
            progress = false;
            for (usize index = 0; index < roots.Size(); ++index) {
                if (placed[index]) {
                    continue;
                }

                auto tree = merged.Resolve<WidgetTree>(mergedAccess, mergedTree);
                if (!tree) {
                    return Result<WidgetTemplate>::Failure(tree.Error());
                }

                // 찾는 동안 넣은 내용도 보이도록 root에서 다시 찾는다(slot 내용은 아직 root
                // 밖이다).
                auto found = tree.Value().Get().Value()->FindWidget(merged, names[index]);
                if (!found) {
                    if (found.Error() == ErrorCode::NotFound) {
                        continue;
                    }

                    return Result<WidgetTemplate>::Failure(found.Error());
                }

                auto slot = merged.ResolveForWrite<NamedSlotWidget>(mergedAccess, found.Value());
                if (!slot) {
                    // 이름이 같은 Widget이 slot이 아니면 그 이름의 slot은 없다.
                    if (slot.Error() == ErrorCode::TypeMismatch) {
                        continue;
                    }

                    return Result<WidgetTemplate>::Failure(slot.Error());
                }

                NamedSlotWidget& target = *slot.Value().Get().Value();
                auto current = target.GetContent(merged);
                if (!current) {
                    return Result<WidgetTemplate>::Failure(current.Error());
                }

                // 원래 트리에서든 앞 에셋에서든 이미 내용이 있으면 거절한다(UE
                // NamedSlotAlreadyFilled).
                if (!current.Value().IsNull()) {
                    return CompileFail(diagnostic, WidgetCompileDiagnosticCode::NamedSlotConflict,
                                       ErrorCode::AlreadyExists, {}, {}, names[index]);
                }

                if (auto set = target.SetContent(merged, roots[index]); !set) {
                    return Result<WidgetTemplate>::Failure(set.Error());
                }

                placed[index] = true;
                progress = true;
            }
        }

        for (usize index = 0; index < placed.Size(); ++index) {
            if (!placed[index]) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::NamedSlotMissing,
                                   ErrorCode::NotFound, {}, {}, names[index]);
            }
        }

        // 사슬 전체 유일성: 안정 ID(IndexWidgets가 겹침을 AlreadyExists로 거절)와 이름.
        auto tree = merged.Resolve<WidgetTree>(mergedAccess, mergedTree);
        if (!tree) {
            return Result<WidgetTemplate>::Failure(tree.Error());
        }

        auto all = tree.Value().Get().Value()->GetAllWidgets(merged);
        if (!all) {
            return Result<WidgetTemplate>::Failure(all.Error());
        }

        if (auto indexed = tree.Value().Get().Value()->IndexWidgets(merged); !indexed) {
            return CompileFail(diagnostic,
                               indexed.Error() == ErrorCode::AlreadyExists
                                   ? WidgetCompileDiagnosticCode::DuplicateStableId
                                   : WidgetCompileDiagnosticCode::None,
                               indexed.Error());
        }

        // 이름은 ASCII 대소문자를 무시해 비교한다(FindWidget과 같다).
        Array<String> seen(allocator);
        for (const ObjectHandle widget : all.Value()) {
            String name(allocator);
            if (auto read = merged.GetName(mergedAccess, widget, name); !read) {
                return Result<WidgetTemplate>::Failure(read.Error());
            }

            for (const String& prior : seen) {
                if (EqualsIgnoringAsciiCase(prior.View(), name.View())) {
                    return CompileFail(diagnostic, WidgetCompileDiagnosticCode::DuplicateWidgetName,
                                       ErrorCode::AlreadyExists);
                }
            }

            if (auto kept = seen.TryPushBack(Move(name)); !kept) {
                return Result<WidgetTemplate>::Failure(kept.Error());
            }
        }
    }

    // 결합·애니메이션·확장 자료는 사슬 위에서 아래 순서로 합친다.
    WidgetCompileSource parts(allocator);
    parts.treeObjects = &merged;
    parts.tree = mergedTree;
    parts.treeOwner = holder.Handle();
    parts.controller = controller_;
    for (usize level = chain.Size(); level > 0; --level) {
        const ChainAsset& entry = chain[level - 1];
        Result<void> added = Result<void>::Success();
        for (usize index = 0; added && index < entry.animations.Size(); ++index) {
            added = parts.animations.TryPushBack({entry.animations[index], entry.asset});
        }

        for (usize index = 0; added && index < entry.bindings.Size(); ++index) {
            added = parts.bindings.TryPushBack({entry.bindings[index], entry.controller});
        }

        for (usize index = 0; added && index < entry.events.Size(); ++index) {
            added = parts.events.TryPushBack(entry.events[index]);
        }

        if (added) {
            added = parts.animationEvents.TryAppend(entry.animationEvents.View());
        }

        if (added) {
            added = parts.extensions.TryAppend(entry.extensions.View());
        }

        if (!added) {
            return Result<WidgetTemplate>::Failure(added.Error());
        }
    }

    auto compiled = CompileFrom(source, parts, allocator, events, diagnostic);
    {
        ObjectAccessScope scope(mergedAccess);
        holder.Reset();
    }

    return compiled;
}

Result<WidgetTemplate> WidgetAsset::CompileFrom(ObjectRegistry& source,
                                                const WidgetCompileSource& parts,
                                                Allocator& allocator,
                                                const WidgetEventCatalog* events,
                                                WidgetCompileDiagnostic* diagnostic) noexcept {
    ObjectRegistry& objects = *parts.treeObjects;
    const auto access = source.OwnerAccess();
    const auto treeAccess = objects.OwnerAccess();
    auto controller = parts.controller.Resolve(source.Types());
    if (!controller) {
        return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ControllerMismatch,
                           controller.Error());
    }

    if (controller.Value().Schema().flags & static_cast<uint32>(TypeFlags::Abstract)) {
        return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ControllerMismatch,
                           ErrorCode::InvalidArgument);
    }

    WidgetTemplate result(allocator);
    result.controller_ = parts.controller;
    result.eventCatalog_ = events;
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Include;
    options.writeNodeTable = true;
    HashMap<Guid, usize> targets(allocator);
    Array<ObjectHandle> nodes(allocator);
    // 트리 노드 형식이다(결합 검사 — 트리 Registry 범위 밖에서 쓴다).
    Array<TypeId> nodeTypes(allocator);
    // 트리 노드 위젯의 slot 형식이다(slot이 없거나 위젯이 아니면 빈 ID — 속성 트랙 검사 RUI1018).
    Array<TypeId> slotTypes(allocator);
    {
        ObjectAccessScope scope(treeAccess);
        const auto tree = parts.tree;
        auto outer = objects.GetOuter(treeAccess, tree);
        if (!outer || outer.Value() != parts.treeOwner) {
            return Result<WidgetTemplate>::Failure(ErrorCode::WrongContext);
        }

        auto treeBorrow = objects.Resolve<WidgetTree>(treeAccess, tree);
        if (!treeBorrow) {
            return Result<WidgetTemplate>::Failure(treeBorrow.Error());
        }

        auto members = treeBorrow.Value().Get().Value()->IndexWidgets(objects);
        if (!members) {
            return CompileFail(diagnostic,
                               members.Error() == ErrorCode::AlreadyExists
                                   ? WidgetCompileDiagnosticCode::DuplicateStableId
                                   : WidgetCompileDiagnosticCode::None,
                               members.Error());
        }

        auto graph = SaveObjectGraphSet(allocator, objects, treeAccess, {&tree, 1}, options);
        if (!graph) {
            return Result<WidgetTemplate>::Failure(graph.Error());
        }

        if (auto copied = nodes.TryAppend(graph.Value().Nodes()); !copied) {
            return Result<WidgetTemplate>::Failure(copied.Error());
        }

        for (usize i = 0; i < nodes.Size(); ++i) {
            auto type = objects.AcquireType(treeAccess, nodes[i]);
            if (!type) {
                return Result<WidgetTemplate>::Failure(type.Error());
            }

            if (auto kept = nodeTypes.TryPushBack(type.Value().Schema().id); !kept) {
                return Result<WidgetTemplate>::Failure(kept.Error());
            }
        }

        if (auto sized = slotTypes.TryResize(nodes.Size()); !sized) {
            return Result<WidgetTemplate>::Failure(sized.Error());
        }

        for (usize i = 1; i < nodes.Size(); ++i) {
            auto parent = objects.GetOuter(treeAccess, nodes[i]);
            if (!parent) {
                return Result<WidgetTemplate>::Failure(parent.Error());
            }

            // 다른 UserWidget의 내부 트리와 슬롯은 인스턴스에 복제하되 이 컨트롤러의 결합
            // 후보에서는 제외한다.
            if (parent.Value() == parts.treeOwner) {
                return Result<WidgetTemplate>::Failure(ErrorCode::WrongContext);
            }

            if (parent.Value() != tree) {
                continue;
            }

            auto widget = objects.Resolve<Widget>(treeAccess, nodes[i]);
            if (!widget) {
                return Result<WidgetTemplate>::Failure(widget.Error());
            }

            const Guid id = widget.Value().Get().Value()->StableId();
            if (!members.Value().Contains(id) || targets.Contains(id)) {
                return CompileFail(diagnostic,
                                   targets.Contains(id)
                                       ? WidgetCompileDiagnosticCode::DuplicateStableId
                                       : WidgetCompileDiagnosticCode::None,
                                   ErrorCode::InvalidArgument, id);
            }

            auto inserted = targets.Insert(id, i);
            if (!inserted) {
                return Result<WidgetTemplate>::Failure(inserted.Error());
            }

            const ObjectHandle slot = widget.Value().Get().Value()->Slot();
            if (slot.IsNull()) {
                continue;
            }

            auto slotType = objects.AcquireType(treeAccess, slot);
            if (!slotType) {
                return Result<WidgetTemplate>::Failure(slotType.Error());
            }

            slotTypes[i] = slotType.Value().Schema().id;
        }

        // Explicit navigation 대상은 이 트리의 Widget이어야 한다(51.9절 RUI1009).
        for (usize i = 1; i < nodes.Size(); ++i) {
            auto widget = objects.Resolve<Widget>(treeAccess, nodes[i]);
            if (!widget) {
                if (widget.Error() == ErrorCode::TypeMismatch) {
                    continue;
                }

                return Result<WidgetTemplate>::Failure(widget.Error());
            }

            const Widget& value = *widget.Value().Get().Value();
            // 목록 노드의 엔트리 에셋은 기록만 하고 WidgetTemplateLibrary가 푼다(53.7.3절 2항).
            if (auto list = objects.Resolve<ListViewWidget>(treeAccess, nodes[i])) {
                const ListViewWidget& view = *list.Value().Get().Value();
                const SoftObjectRef<WidgetAsset>& entry = view.EntryWidgetAssetRef();
                if (!entry.IsNull()) {
                    // 클래스와 에셋을 둘 다 주었거나 대표 객체가 아닌 객체를 가리킴(RUI1020).
                    if (!view.EntryWidgetClass().IsNull() || entry.objectPath.ByteCount() != 0) {
                        return CompileFail(diagnostic,
                                           WidgetCompileDiagnosticCode::ListEntryInvalid,
                                           ErrorCode::InvalidArgument, value.StableId());
                    }

                    WidgetTemplate::EntryAsset record(allocator);
                    record.nodeIndex = i;
                    record.asset = entry.asset;
                    record.widget = value.StableId();
                    if (auto named = record.viewModel.TryAssign(view.EntryViewModel()); !named) {
                        return Result<WidgetTemplate>::Failure(named.Error());
                    }

                    if (auto kept = result.entryAssets_.TryPushBack(Move(record)); !kept) {
                        return Result<WidgetTemplate>::Failure(kept.Error());
                    }
                }
            } else if (list.Error() != ErrorCode::TypeMismatch) {
                return Result<WidgetTemplate>::Failure(list.Error());
            }

            // 서식 텍스트의 스타일 시트도 기록만 한다(53.9.2절 3항).
            if (auto rich = objects.Resolve<RichTextBlockWidget>(treeAccess, nodes[i])) {
                const SoftObjectRef<RichTextStyleSheet>& sheet =
                    rich.Value().Get().Value()->StyleSheetAssetRef();
                if (!sheet.IsNull()) {
                    // 대표 객체가 아닌 객체를 가리킴(RUI1022).
                    if (sheet.objectPath.ByteCount() != 0) {
                        return CompileFail(diagnostic,
                                           WidgetCompileDiagnosticCode::TextStyleSheetInvalid,
                                           ErrorCode::InvalidArgument, value.StableId());
                    }

                    WidgetTemplate::StyleSheetAsset record;
                    record.nodeIndex = i;
                    record.asset = sheet.asset;
                    record.widget = value.StableId();
                    if (auto kept = result.styleSheets_.TryPushBack(Move(record)); !kept) {
                        return Result<WidgetTemplate>::Failure(kept.Error());
                    }
                }
            } else if (rich.Error() != ErrorCode::TypeMismatch) {
                return Result<WidgetTemplate>::Failure(rich.Error());
            }

            for (uint8 direction = 0; direction <= static_cast<uint8>(FocusDirection::Previous);
                 ++direction) {
                const NavigationBoundary rule =
                    value.GetNavigationRule(static_cast<FocusDirection>(direction));
                if (rule.rule == NavigationRule::Explicit &&
                    !members.Value().Contains(rule.target)) {
                    return CompileFail(diagnostic,
                                       WidgetCompileDiagnosticCode::NavigationTargetMissing,
                                       ErrorCode::NotFound, value.StableId());
                }
            }
        }

        result.graph_ = graph.Value().TakeBytes();
    }

    HashMap<Guid, usize> clipIds(allocator);
    Array<TypeId> clipTypes(allocator);
    {
        ObjectAccessScope scope(access);
        for (const auto& entry : parts.animations) {
            auto parent = source.GetOuter(access, entry.clip);
            if (!parent || parent.Value() != entry.owner) {
                return Result<WidgetTemplate>::Failure(parent ? ErrorCode::WrongContext
                                                              : parent.Error());
            }

            auto borrowed = source.Resolve<WidgetAnimation>(access, entry.clip);
            if (!borrowed) {
                return Result<WidgetTemplate>::Failure(borrowed.Error());
            }

            const auto* clip = borrowed.Value().Get().Value();
            if (clip->StableId() == Guid{} ||
                (clip->Tracks().IsEmpty() && clip->EventKeys().IsEmpty()) ||
                !math::IsFinite(clip->Duration()) || clip->Duration() <= 0) {
                return Result<WidgetTemplate>::Failure(ErrorCode::InvalidArgument);
            }

            if (targets.Contains(clip->StableId())) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::DuplicateStableId,
                                   ErrorCode::AlreadyExists, clip->StableId());
            }

            auto unique = clipIds.Insert(clip->StableId(), result.animations_.Size());
            if (!unique || unique.Value() != InsertOutcome::Inserted) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::DuplicateStableId,
                                   unique ? ErrorCode::AlreadyExists : unique.Error(),
                                   clip->StableId());
            }

            // 트랙 검사·중복·Scalar/Vector 혼합은 재생(Bind)과 같은 규칙이다(41.13절 3항).
            if (auto valid = ValidateWidgetAnimationTracks(clip->Tracks()); !valid) {
                return Result<WidgetTemplate>::Failure(valid.Error());
            }

            for (const auto& track : clip->Tracks()) {
                if (track.target != Guid{} && !targets.Contains(track.target)) {
                    return CompileFail(diagnostic,
                                       WidgetCompileDiagnosticCode::AnimationTargetMissing,
                                       ErrorCode::NotFound, track.target);
                }

                if (!IsPropertyChannel(static_cast<WidgetAnimationChannel>(track.channel))) {
                    continue;
                }

                // 값 객체 형식이다: 빈 대상은 UserWidget 자신(slot이 없다), 그 밖은 트리 노드나 그
                // slot이다.
                TypeId owner{};
                if (track.target == Guid{}) {
                    owner = track.slot ? TypeId{} : controller.Value().Schema().id;
                } else {
                    const usize node = *targets.Find(track.target);
                    owner = track.slot ? slotTypes[node] : nodeTypes[node];
                }

                if (auto checked = CheckAnimationProperty(source, track, owner); !checked) {
                    return CompileFail(diagnostic,
                                       WidgetCompileDiagnosticCode::AnimationPropertyInvalid,
                                       checked.Error(), clip->StableId());
                }
            }

            // 이벤트 키: 시각 규칙과 controller 함수 규칙이다(53.6.3절 1항 — RUI1019).
            if (auto keys = ValidateWidgetAnimationEventKeys(clip->EventKeys(), clip->Duration());
                !keys) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::AnimationEventInvalid,
                                   keys.Error(), clip->StableId());
            }

            for (const auto& key : clip->EventKeys()) {
                auto function = FindWidgetAnimationEventFunction(
                    source.Types(), controller.Value().Schema().id, key.function);
                if (!function) {
                    return CompileFail(diagnostic,
                                       WidgetCompileDiagnosticCode::AnimationEventInvalid,
                                       function.Error(), clip->StableId());
                }
            }

            auto type = source.AcquireType(access, entry.clip);
            if (!type) {
                return Result<WidgetTemplate>::Failure(type.Error());
            }

            auto bytes = SaveObjectGraph(allocator, source, access, entry.clip, options);
            if (!bytes) {
                return Result<WidgetTemplate>::Failure(bytes.Error());
            }

            auto stored = result.animations_.TryPushBack(Move(bytes.Value()));
            if (stored) {
                stored = clipTypes.TryPushBack(type.Value().Schema().id);
            }

            if (!stored) {
                return Result<WidgetTemplate>::Failure(stored.Error());
            }
        }
    }

    // 애니메이션 사건 결합: 사슬의 애니메이션이고 controller 함수 규칙을 지킨다(53.6.3절 3항 —
    // RUI1019, 대상 칸은 결합의 애니메이션 ID).
    for (const auto& binding : parts.animationEvents) {
        if (!clipIds.Contains(binding.animation)) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::AnimationEventInvalid,
                               ErrorCode::NotFound, binding.animation);
        }

        auto function = FindWidgetAnimationEventFunction(
            source.Types(), controller.Value().Schema().id, binding.function);
        if (!function) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::AnimationEventInvalid,
                               function.Error(), binding.animation);
        }
    }

    if (auto copied = result.animationEvents_.TryAppend(parts.animationEvents.View()); !copied) {
        return Result<WidgetTemplate>::Failure(copied.Error());
    }

    // 노드·클립 형식이 type의 파생인지다(형식 테이블로 본다 — Registry 범위가 필요 없다).
    const auto isA = [&](TypeId actual, TypeId wanted) noexcept {
        auto lease = source.Types().Acquire(actual);
        return lease && lease.Value().IsA(wanted);
    };

    for (const auto& entry : parts.bindings) {
        const WidgetBinding& binding = entry.binding;
        for (const auto& prior : result.bindings_) {
            if (prior.field == binding.field) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                                   ErrorCode::AlreadyExists, binding.widget, binding.field);
            }
        }

        if (binding.widget == Guid{}) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                               ErrorCode::InvalidArgument, {}, binding.field);
        }

        // 필드는 그 결합을 둔 에셋의 컨트롤러에서 찾는다(파생 사슬 — 51.8절 UG4a 3항).
        auto declaring = entry.controller.Resolve(source.Types());
        if (!declaring) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::ControllerMismatch,
                               declaring.Error());
        }

        const auto index = declaring.Value().FieldIndex(binding.field);
        if (index == TypeLease::NoField) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingFieldMissing,
                               ErrorCode::NotFound, binding.widget, binding.field);
        }

        const auto& field = declaring.Value().Schema().fields[index];
        const auto* ops = declaring.Value().FieldOps(index);
        if (field.value.kind != ValueKind::ObjectReference || !ops || !ops->writeStaged) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingTypeMismatch,
                               ErrorCode::TypeMismatch, binding.widget, binding.field);
        }

        auto expected = source.Types().Acquire(field.value.type);
        if (!expected) {
            return Result<WidgetTemplate>::Failure(expected.Error());
        }

        const bool animation = expected.Value().IsNativeA(NativeTypeKey<WidgetAnimation>());
        if (!animation && !expected.Value().IsNativeA(NativeTypeKey<Widget>())) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingTypeMismatch,
                               ErrorCode::TypeMismatch, binding.widget, binding.field);
        }

        const auto* node = animation ? clipIds.Find(binding.widget) : targets.Find(binding.widget);
        if (!node &&
            (animation ? targets.Contains(binding.widget) : clipIds.Contains(binding.widget))) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingTypeMismatch,
                               ErrorCode::TypeMismatch, binding.widget, binding.field);
        }

        if (!node && !binding.optional) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingTargetMissing,
                               ErrorCode::NotFound, binding.widget, binding.field);
        }

        if (node && !isA(animation ? clipTypes[*node] : nodeTypes[*node], field.value.type)) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingTypeMismatch,
                               ErrorCode::TypeMismatch, binding.widget, binding.field);
        }

        auto stored = result.bindings_.TryPushBack(
            {declaring.Value().Schema().id, binding.field, node ? *node : IndexNone, animation});
        if (!stored) {
            return Result<WidgetTemplate>::Failure(stored.Error());
        }
    }

    for (const auto& binding : parts.events) {
        if (!events) {
            return Result<WidgetTemplate>::Failure(ErrorCode::NotReady);
        }

        const auto* node = targets.Find(binding.widget);
        if (!node) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingTargetMissing,
                               ErrorCode::NotFound, binding.widget);
        }

        WidgetTemplate::EventConnection* group = nullptr;
        for (auto& prior : result.events_) {
            if (prior.nodeIndex == *node && prior.bindings[0].eventId == binding.eventId) {
                group = &prior;
                break;
            }
        }

        auto actual = source.Types().Acquire(nodeTypes[*node]);
        if (!actual) {
            return Result<WidgetTemplate>::Failure(actual.Error());
        }

        auto valid = events->Validate(actual.Value(), controller.Value(), binding);
        if (!valid) {
            return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                               valid.Error(), binding.widget);
        }

        if (!group) {
            auto added = result.events_.TryEmplaceBack(WidgetTemplate::EventConnection{
                Array<WidgetEventBinding>(allocator), actual.Value().Schema().id, *node});
            if (!added) {
                return Result<WidgetTemplate>::Failure(added.Error());
            }

            group = added.Value();
        }

        for (const auto& prior : group->bindings) {
            if (prior.methodId == binding.methodId) {
                return CompileFail(diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                                   ErrorCode::AlreadyExists, binding.widget);
            }
        }

        auto stored = group->bindings.TryPushBack(binding);
        if (!stored) {
            return Result<WidgetTemplate>::Failure(stored.Error());
        }
    }

    // 확장 자료는 클래스마다 사슬 위에서 아래 순서로 모아 그 클래스의 첫 자료에 한 번 Compile한다
    // (53.5.1절 1항 — UE 확장도 클래스마다 하나다).
    const auto sourceAccess = source.OwnerAccess();
    Array<TypeId> extensionTypes(allocator);
    for (const ObjectHandle extension : parts.extensions) {
        auto type = source.AcquireType(sourceAccess, extension);
        if (!type) {
            return Result<WidgetTemplate>::Failure(type.Error());
        }

        if (auto kept = extensionTypes.TryPushBack(type.Value().Schema().id); !kept) {
            return Result<WidgetTemplate>::Failure(kept.Error());
        }
    }

    const WidgetExtensionCompileContext context{source,  allocator,        parts.controller.Id(),
                                                targets, nodeTypes.View(), diagnostic};
    Array<ObjectHandle> group(allocator);
    for (usize first = 0; first < parts.extensions.Size(); ++first) {
        bool seen = false;
        for (usize prior = 0; prior < first; ++prior) {
            seen = seen || extensionTypes[prior] == extensionTypes[first];
        }

        if (seen) {
            continue;
        }

        group.Clear();
        for (usize index = first; index < parts.extensions.Size(); ++index) {
            if (extensionTypes[index] != extensionTypes[first]) {
                continue;
            }

            if (auto kept = group.TryPushBack(parts.extensions[index]); !kept) {
                return Result<WidgetTemplate>::Failure(kept.Error());
            }
        }

        auto data = source.Resolve<WidgetAssetExtension>(sourceAccess, group[0]);
        if (!data) {
            return Result<WidgetTemplate>::Failure(data.Error());
        }

        auto compiled = data.Value().Get().Value()->Compile(context, group.View());
        if (!compiled) {
            return Result<WidgetTemplate>::Failure(compiled.Error());
        }

        if (!compiled.Value()) {
            continue;
        }

        if (auto kept = result.extensions_.TryPushBack(Move(compiled.Value())); !kept) {
            return Result<WidgetTemplate>::Failure(kept.Error());
        }
    }

    return Result<WidgetTemplate>::Success(Move(result));
}

} // namespace rocks::ui
