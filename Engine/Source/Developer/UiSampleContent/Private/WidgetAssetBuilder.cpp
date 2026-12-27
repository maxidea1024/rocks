#include <UiSampleContent/WidgetAssetBuilder.h>

#include <InputActions/InputAction.generated.h>
#include <InputActions/InputContext.generated.h>
#include <Localization/CodeTextId.h>
#include <UiWidget/Core/AlignedWidgetSlot.generated.h>
#include <UiWidget/Core/PanelWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/StackWidgetSlot.generated.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/ViewModel/ViewModelConversions.generated.h>

namespace rocks::commandlet_host {

Result<Text> MakeAssetText(Guid id, StringView source) noexcept {
    return Text::Localized(id, CodeTextSourceRevision(source), source);
}

Result<void> BuildButtonAction(ObjectRegistry& objects, ObjectHandle asset, Guid textId,
                               StringView displayName) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<input::InputAction>(access, asset);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    auto name = MakeAssetText(textId, displayName);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    input::InputAction& action = *borrow.Value().Get().Value();
    action.settings.description = Move(name.Value());
    action.settings.valueType = input::InputValueType::Boolean;
    return Result<void>::Success();
}

Result<void> BindActionKeys(ObjectRegistry& objects, ObjectHandle context, ObjectHandle action,
                            Guid actionId, Span<const StringView> keys) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto borrow = objects.ResolveForWrite<input::InputContext>(access, context);
    if (!borrow) {
        return Result<void>::Failure(borrow.Error());
    }

    input::InputContext& owner = *borrow.Value().Get().Value();
    if (auto linked = objects.AddReference(access, context, owner.actions, action); !linked) {
        return linked;
    }

    for (const StringView key : keys) {
        input::InputBinding binding(objects.ObjectAllocator());
        binding.action = actionId;
        if (auto assigned = binding.key.TryAssign(key); !assigned) {
            return assigned;
        }

        if (auto added = owner.data.bindings.TryPushBack(Move(binding)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

WidgetAssetBuilder::WidgetAssetBuilder(ObjectRegistry& objects) noexcept
    : objects_(objects), access_(objects.OwnerAccess()) {
}

Result<void> WidgetAssetBuilder::Open(ObjectHandle asset,
                                      ClassRef<ui::UserWidget> controller) noexcept {
    auto widgetAsset = objects_.ResolveForWrite<ui::WidgetAsset>(access_, asset);
    if (!widgetAsset) {
        return Result<void>::Failure(widgetAsset.Error());
    }

    ui::WidgetAsset& design = *widgetAsset.Value().Get().Value();
    design.SetController(controller);
    if (auto initialized = design.Initialize(objects_); !initialized) {
        return initialized;
    }

    auto data = design.CreateExtension(objects_, GeneratedType<ui::ViewModelAssetData>::Id());
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    tree_ = design.Tree();
    models_ = data.Value().Handle();
    return Result<void>::Success();
}

Result<ObjectHandle> WidgetAssetBuilder::AddWidget(ObjectHandle parent, TypeId type,
                                                   StringView name,
                                                   const ui::StackSlot* layout) noexcept {
    auto tree = objects_.ResolveForWrite<ui::WidgetTree>(access_, tree_);
    if (!tree) {
        return Result<ObjectHandle>::Failure(tree.Error());
    }

    ui::WidgetTree& hierarchy = *tree.Value().Get().Value();
    auto made = hierarchy.ConstructWidget(objects_, type, name);
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle widget = made.Value().Handle();
    if (parent.IsNull()) {
        auto rooted = hierarchy.SetRoot(objects_, widget);
        return rooted ? Result<ObjectHandle>::Success(widget)
                      : Result<ObjectHandle>::Failure(rooted.Error());
    }

    auto panel = objects_.ResolveForWrite<ui::PanelWidget>(access_, parent);
    if (!panel) {
        return Result<ObjectHandle>::Failure(panel.Error());
    }

    auto slot = panel.Value().Get().Value()->AddChild(objects_, widget);
    if (!slot) {
        return slot;
    }

    if (layout != nullptr) {
        auto placed =
            Edit<ui::StackWidgetSlot>(slot.Value(), [&](ui::StackWidgetSlot& value) noexcept {
                return value.SetLayout(objects_, *layout);
            });
        if (!placed) {
            return Result<ObjectHandle>::Failure(placed.Error());
        }
    }

    return Result<ObjectHandle>::Success(widget);
}

Result<void> WidgetAssetBuilder::Place(ObjectHandle child,
                                       const ui::SlotPlacement& placement) noexcept {
    auto widget = objects_.Resolve<ui::Widget>(access_, child);
    if (!widget) {
        return Result<void>::Failure(widget.Error());
    }

    return Edit<ui::AlignedWidgetSlot>(widget.Value().Get().Value()->Slot(),
                                       [&](ui::AlignedWidgetSlot& value) noexcept {
                                           return value.SetLayout(objects_, placement);
                                       });
}

Result<void> WidgetAssetBuilder::Define(Guid id, StringView name, TypeId type) noexcept {
    ui::ViewModelDefinition definition(objects_.ObjectAllocator());
    definition.id = id;
    definition.type = type;
    definition.creation = ui::ViewModelCreation::Manual;
    if (auto named = definition.name.TryAssign(name); !named) {
        return named;
    }

    return Edit<ui::ViewModelAssetData>(models_, [&](ui::ViewModelAssetData& data) noexcept {
        return data.AddDefinition(definition);
    });
}

Result<void> WidgetAssetBuilder::Bind(Guid id, Guid source, Guid sourceField, ObjectHandle widget,
                                      Guid targetField, Guid conversion) noexcept {
    Guid target{};
    {
        auto borrow = objects_.Resolve<ui::Widget>(access_, widget);
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        target = borrow.Value().Get().Value()->StableId();
    }

    const bool converts = conversion != Guid{};
    ui::ViewModelBinding binding{.id = id, .source = source};
    binding.sourceField = converts ? Guid{} : sourceField;
    binding.widget = target;
    binding.targetField = targetField;
    auto bound = Edit<ui::ViewModelAssetData>(
        models_, [&](ui::ViewModelAssetData& data) noexcept { return data.AddBinding(binding); });
    if (!bound || !converts) {
        return bound;
    }

    Allocator& allocator = objects_.ObjectAllocator();
    ui::ViewModelConversion convert(allocator);
    convert.binding = id;
    convert.owner = GeneratedType<ui::ViewModelConversions>::Id();
    convert.function = conversion;
    ui::ViewModelConversionArgument argument(allocator);
    argument.source = source;
    argument.sourceField = sourceField;
    if (auto pushed = convert.arguments.TryPushBack(Move(argument)); !pushed) {
        return pushed;
    }

    return Edit<ui::ViewModelAssetData>(models_, [&](ui::ViewModelAssetData& data) noexcept {
        return data.AddConversion(convert);
    });
}

} // namespace rocks::commandlet_host
