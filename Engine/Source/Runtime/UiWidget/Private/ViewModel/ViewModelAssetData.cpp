#include "ViewModelInstanceSetup.h"
#include <UiWidget/ViewModel/ViewModelAssetData.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/Core/Widget.generated.h>

#include <Core/Text/NameComponent.h>

namespace rocks::ui {

namespace {

using ViewModelCompileResult = Result<SharedPtr<const WidgetTemplateExtension>>;

// Compile한 ViewModel 자료를 인스턴스마다 WidgetViewModels로 만든다(UE UMVVMViewClass가 view를
// 만드는 자리).
class ViewModelTemplateExtension final : public WidgetTemplateExtension {
public:
    explicit ViewModelTemplateExtension(SharedPtr<const ViewModelViewData> view) noexcept
        : view_(Move(view)) {
    }

    Result<ObjectHandle> CreateInstance(ConstructionContext& stage, ObjectHandle owner,
                                        Span<const ObjectHandle> nodes) const noexcept override {
        return ViewModelInstanceSetup::Create(stage, owner, view_, nodes);
    }

private:
    SharedPtr<const ViewModelViewData> view_;
};

ViewModelCompileResult ViewModelCompileFail(WidgetCompileDiagnostic* diagnostic,
                                            WidgetCompileDiagnosticCode code, ErrorCode error,
                                            Guid widget = {}, Guid field = {}) noexcept {
    if (diagnostic != nullptr) {
        diagnostic->code =
            error == ErrorCode::OutOfMemory ? WidgetCompileDiagnosticCode::None : code;
        diagnostic->widget = widget;
        diagnostic->field = field;
        diagnostic->slot.Clear();
    }

    return ViewModelCompileResult::Failure(error);
}

// 결합 검사 오류를 진단 코드로 바꾼다(UG5 테이블 — 없는 필드·형식·그 밖).
WidgetCompileDiagnosticCode ViewModelBindingDiagnostic(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::NotFound:
        return WidgetCompileDiagnosticCode::BindingFieldMissing;
    case ErrorCode::TypeMismatch:
        return WidgetCompileDiagnosticCode::BindingTypeMismatch;
    default:
        return WidgetCompileDiagnosticCode::BindingInvalid;
    }
}

// 노드 번호의 노드 칸 번호다(없으면 칸을 더한다).
Result<usize> ViewModelNodeSlot(Array<usize>& slots, usize node) noexcept {
    for (usize index = 0; index < slots.Size(); ++index) {
        if (slots[index] == node) {
            return Result<usize>::Success(index);
        }
    }

    auto added = slots.TryPushBack(node);
    if (!added) {
        return Result<usize>::Failure(added.Error());
    }

    return Result<usize>::Success(slots.Size() - 1);
}

// 사슬 자료 하나의 정의를 검사해 view에 더한다.
ViewModelCompileResult AppendViewModelDefinitions(const WidgetExtensionCompileContext& context,
                                                  Span<const ViewModelDefinition> definitions,
                                                  ViewModelViewData& view) noexcept {
    for (const auto& definition : definitions) {
        for (const auto& known : view.definitions) {
            if (known.id == definition.id || known.name.View() == definition.name.View()) {
                return ViewModelCompileFail(context.diagnostic,
                                            WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                            ErrorCode::AlreadyExists, definition.id);
            }
        }

        auto type = context.source.Types().Acquire(definition.type);
        if (!type) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        type.Error(), definition.id);
        }

        // 전역 모음·속성 경로·해석기·문맥은 UH1a2다(53.5.1절 6–7항) — 그 전에는 거절한다.
        if (definition.creation != ViewModelCreation::Manual &&
            definition.creation != ViewModelCreation::CreateInstance) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        ErrorCode::Unsupported, definition.id);
        }

        // CreateInstance는 Construct마다 만들 수 있는 클래스여야 한다(Abstract면 만들 수 없다).
        const bool abstract =
            (type.Value().Schema().flags & static_cast<uint32>(TypeFlags::Abstract)) != 0;
        if (definition.creation == ViewModelCreation::CreateInstance && abstract) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        ErrorCode::Unsupported, definition.id);
        }

        // 이름은 CreateInstance 객체 이름으로도 쓴다(이름 구성 요소 규칙).
        if (auto valid = ValidateNameComponent(definition.name.View(), context.allocator); !valid) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        valid.Error(), definition.id);
        }

        CompiledViewModelDefinition compiled(context.allocator);
        auto named = compiled.name.TryAssign(definition.name.View());
        if (!named) {
            return ViewModelCompileResult::Failure(named.Error());
        }

        compiled.id = definition.id;
        compiled.type = definition.type;
        compiled.creation = definition.creation;
        // 수동 소스는 늘 선택이다(UE MVVMViewBlueprintCompiler.cpp 2781–2785행).
        compiled.optional = definition.optional || definition.creation == ViewModelCreation::Manual;
        compiled.settable = definition.settable || definition.creation == ViewModelCreation::Manual;
        auto stored = view.definitions.TryPushBack(Move(compiled));
        if (!stored) {
            return ViewModelCompileResult::Failure(stored.Error());
        }
    }

    return ViewModelCompileResult::Success({});
}

} // namespace

ViewModelAssetData::ViewModelAssetData(Allocator& allocator) noexcept
    : WidgetAssetExtension(allocator), definitions_(allocator), bindings_(allocator) {
}

Result<void> ViewModelAssetData::AddDefinition(const ViewModelDefinition& definition) noexcept {
    if (definition.id == Guid{} || definition.name.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& known : definitions_) {
        if (known.id == definition.id || known.name.View() == definition.name.View()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    ViewModelDefinition copy(definitions_.GetAllocator());
    auto named = copy.name.TryAssign(definition.name.View());
    if (!named) {
        return named;
    }

    copy.id = definition.id;
    copy.type = definition.type;
    copy.creation = definition.creation;
    copy.optional = definition.optional;
    copy.settable = definition.settable;
    return definitions_.TryPushBack(Move(copy));
}

Result<void> ViewModelAssetData::AddBinding(const ViewModelBinding& binding) noexcept {
    if (binding.id == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const auto& known : bindings_) {
        if (known.id == binding.id) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return bindings_.TryPushBack(binding);
}

Span<const ViewModelDefinition> ViewModelAssetData::Definitions() const noexcept {
    return definitions_.View();
}

Span<const ViewModelBinding> ViewModelAssetData::Bindings() const noexcept {
    return bindings_.View();
}

ViewModelCompileResult ViewModelAssetData::Compile(const WidgetExtensionCompileContext& context,
                                                   Span<const ObjectHandle> chain) const noexcept {
    auto& allocator = context.allocator;
    auto made = SharedPtr<ViewModelViewData>::TryMake(allocator, allocator);
    if (!made) {
        return ViewModelCompileResult::Failure(made.Error());
    }

    ViewModelViewData& view = *made.Value();
    const auto access = context.source.OwnerAccess();
    // 사슬 자료를 부모 먼저 모은다(정의는 바로 검사하고, 결합은 정의가 다 모인 뒤 푼다).
    Array<ViewModelBinding> bindings(allocator);
    for (const ObjectHandle handle : chain) {
        auto data = context.source.Resolve<ViewModelAssetData>(access, handle);
        if (!data) {
            return ViewModelCompileResult::Failure(data.Error());
        }

        const ViewModelAssetData& level = *data.Value().Get().Value();
        auto appended = AppendViewModelDefinitions(context, level.definitions_.View(), view);
        if (!appended) {
            return appended;
        }

        for (const auto& binding : level.bindings_) {
            for (const auto& known : bindings) {
                if (known.id == binding.id) {
                    return ViewModelCompileFail(
                        context.diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                        ErrorCode::AlreadyExists, binding.widget, binding.targetField);
                }
            }

            auto kept = bindings.TryPushBack(binding);
            if (!kept) {
                return ViewModelCompileResult::Failure(kept.Error());
            }
        }
    }

    for (const auto& binding : bindings) {
        CompiledViewModelBinding compiled;
        compiled.id = binding.id;
        compiled.kind = binding.sourceKind;
        compiled.sourceField = binding.sourceField;
        compiled.targetField = binding.targetField;
        compiled.mode = binding.mode;
        compiled.enabled = binding.enabled;

        TypeId sourceType = context.controller;
        if (binding.sourceKind == ViewModelSourceKind::Definition) {
            usize found = IndexNone;
            for (usize index = 0; index < view.definitions.Size(); ++index) {
                if (view.definitions[index].id == binding.source) {
                    found = index;
                    break;
                }
            }

            if (found == IndexNone) {
                return ViewModelCompileFail(
                    context.diagnostic, WidgetCompileDiagnosticCode::ViewModelSourceMissing,
                    ErrorCode::NotFound, binding.widget, binding.targetField);
            }

            compiled.source = found;
            sourceType = view.definitions[found].type;
        } else if (binding.sourceKind == ViewModelSourceKind::Widget) {
            const auto* node = context.nodes.Find(binding.source);
            if (!node) {
                return ViewModelCompileFail(
                    context.diagnostic, WidgetCompileDiagnosticCode::ViewModelSourceMissing,
                    ErrorCode::NotFound, binding.widget, binding.targetField);
            }

            auto slot = ViewModelNodeSlot(view.nodes, *node);
            if (!slot) {
                return ViewModelCompileResult::Failure(slot.Error());
            }

            compiled.source = slot.Value();
            sourceType = context.nodeTypes[*node];
        }

        const auto* target = context.nodes.Find(binding.widget);
        if (!target) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::BindingTargetMissing,
                                        ErrorCode::NotFound, binding.widget, binding.targetField);
        }

        auto targetSlot = ViewModelNodeSlot(view.nodes, *target);
        if (!targetSlot) {
            return ViewModelCompileResult::Failure(targetSlot.Error());
        }

        compiled.target = targetSlot.Value();
        for (const auto& known : view.bindings) {
            if (known.target == compiled.target && known.targetField == binding.targetField) {
                return ViewModelCompileFail(
                    context.diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                    ErrorCode::AlreadyExists, binding.widget, binding.targetField);
            }
        }

        auto sourceLease = context.source.Types().Acquire(sourceType);
        if (!sourceLease) {
            return ViewModelCompileResult::Failure(sourceLease.Error());
        }

        auto targetLease = context.source.Types().Acquire(context.nodeTypes[*target]);
        if (!targetLease) {
            return ViewModelCompileResult::Failure(targetLease.Error());
        }

        auto accessor =
            ValidateWidgetPropertyBinding(sourceLease.Value(), targetLease.Value(),
                                          binding.sourceField, binding.targetField, binding.mode);
        if (!accessor) {
            return ViewModelCompileFail(context.diagnostic,
                                        ViewModelBindingDiagnostic(accessor.Error()),
                                        accessor.Error(), binding.widget, binding.targetField);
        }

        compiled.forward = accessor.Value();
        if (binding.mode == ViewModelBindingMode::TwoWay &&
            sourceLease.Value().IsNativeA(NativeTypeKey<Widget>())) {
            // 위젯 소스는 setter로 되돌린다(검사가 이미 setter를 확인했다).
            auto reverse = ResolveWidgetProperty(sourceLease.Value(), binding.sourceField);
            if (!reverse) {
                return ViewModelCompileResult::Failure(reverse.Error());
            }

            compiled.hasReverse = true;
            compiled.reverse = reverse.Value();
        }

        auto stored = view.bindings.TryPushBack(compiled);
        if (!stored) {
            return ViewModelCompileResult::Failure(stored.Error());
        }
    }

    auto extension = SharedPtr<ViewModelTemplateExtension>::TryMake(
        allocator, SharedPtr<const ViewModelViewData>(made.Value()));
    if (!extension) {
        return ViewModelCompileResult::Failure(extension.Error());
    }

    return ViewModelCompileResult::Success(
        SharedPtr<const WidgetTemplateExtension>(extension.Value()));
}

} // namespace rocks::ui
