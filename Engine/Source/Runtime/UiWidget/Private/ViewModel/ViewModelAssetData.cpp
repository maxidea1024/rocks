#include "../Core/ObjectArrayField.h"
#include "ViewModelInstanceSetup.h"
#include "ViewModelVectorBinding.h"
#include <UiWidget/ViewModel/ViewModelAssetData.h>
#include <UiWidget/ViewModel/ViewModelAssetData.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/ViewModel/ViewModelResolver.generated.h>
#include <UiWidget/ViewModel/ViewModelConversionLibrary.generated.h>

#include <Core/Text/NameComponent.h>
#include <Object/FunctionCall.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextValue.h>

namespace rocks::ui {

namespace {

using reflection_text::ParseTextScalar;
using reflection_text::TextCodecContext;
using reflection_text::TextCodecOptions;
using reflection_text::TextDiagnostics;
using reflection_text::TextScalarType;
using reflection_text::TextSource;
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

    Result<ViewModelCreation> FindViewModelCreation(StringView name) const noexcept override {
        for (const CompiledViewModelDefinition& definition : view_->definitions) {
            if (definition.name.View() == name) {
                return Result<ViewModelCreation>::Success(definition.creation);
            }
        }

        return Result<ViewModelCreation>::Failure(ErrorCode::NotFound);
    }

    Result<TypeId> FindViewModelType(StringView name) const noexcept override {
        for (const CompiledViewModelDefinition& definition : view_->definitions) {
            if (definition.name.View() == name) {
                return Result<TypeId>::Success(definition.type);
            }
        }

        return Result<TypeId>::Failure(ErrorCode::NotFound);
    }

    Result<Span<const TypeId>> FindListItemTypes(usize node) const noexcept override {
        for (const CompiledViewModelListItems& items : view_->listItems) {
            if (items.node == node) {
                return Result<Span<const TypeId>>::Success(items.types.View());
            }
        }

        return Result<Span<const TypeId>>::Failure(ErrorCode::NotFound);
    }

private:
    SharedPtr<const ViewModelViewData> view_;
};

// 목록 items 필드의 실효 이름이다(ListViewWidget::items_ — Name = "items").
constexpr StringView ListItemsFieldName = "items";
// 원소 클래스 기반 사슬의 길이 상한이다(등록이 순환을 막지만 깨진 스키마에서 멈추게 한다).
constexpr usize MaxListItemTypeChain = 64;

// 결합 대상이 목록 items인가(53.7.4절 6항 b — ListViewWidget 파생 노드의 실효 이름 items 필드).
bool IsListItemsTarget(const TypeLease& target, Guid field) noexcept {
    if (!target.IsNativeA(NativeTypeKey<ListViewWidget>())) {
        return false;
    }

    const usize index = target.FieldIndex(field);
    if (index == TypeLease::NoField) {
        return false;
    }

    const FieldSchema& schema = target.Schema().fields[index];
    const Span<const char> name = schema.toolName.Size() != 0 ? schema.toolName : schema.name;
    return StringView(name.Data(), name.Size()) == ListItemsFieldName;
}

ViewModelCompileResult ViewModelCompileFail(WidgetCompileDiagnostic* diagnostic,
                                            WidgetCompileDiagnosticCode code, ErrorCode error,
                                            Guid widget = {}, Guid field = {}) noexcept {
    if (diagnostic != nullptr) {
        diagnostic->code =
            error == ErrorCode::OutOfMemory ? WidgetCompileDiagnosticCode::None : code;
        diagnostic->widget = widget;
        diagnostic->field = field;
        diagnostic->slot.Clear();
        diagnostic->entryCode = WidgetCompileDiagnosticCode::None;
    }

    return ViewModelCompileResult::Failure(error);
}

// 목록 items 대상 객체 배열 결합을 검사해 view에 싣는다(53.7.4절 6항 b). compiled는 소스·대상 칸을
// 채운 결합, node는 대상 template 노드 번호다. 실패 원인은 code다(할당·타입 조회 실패는 None).
Result<void> AppendListItemsBinding(ObjectRegistry& registry, ViewModelViewData& view,
                                    const TypeLease& source, const ViewModelBinding& binding,
                                    usize node, CompiledViewModelBinding compiled,
                                    WidgetCompileDiagnosticCode& code) noexcept {
    const auto fail = [&code](WidgetCompileDiagnosticCode reason, ErrorCode error) noexcept {
        code = reason;
        return Result<void>::Failure(error);
    };

    code = WidgetCompileDiagnosticCode::None;
    if (binding.mode != ViewModelBindingMode::OneWay &&
        binding.mode != ViewModelBindingMode::OneTime) {
        return fail(WidgetCompileDiagnosticCode::ViewModelBindingModeInvalid,
                    ErrorCode::InvalidArgument);
    }

    if (source.FieldIndex(binding.sourceField) == TypeLease::NoField) {
        return fail(WidgetCompileDiagnosticCode::BindingFieldMissing, ErrorCode::NotFound);
    }

    TypeId element{};
    if (!IsObjectArrayField(source, binding.sourceField, &element)) {
        return fail(WidgetCompileDiagnosticCode::BindingTypeMismatch, ErrorCode::TypeMismatch);
    }

    if (binding.mode == ViewModelBindingMode::OneWay &&
        source.NotifyIndex(binding.sourceField) == NotifyIndexNone) {
        return fail(WidgetCompileDiagnosticCode::ViewModelNotifyMissing,
                    ErrorCode::InvalidArgument);
    }

    // 목록 차이 반영은 배치 전에 한 번 한다 — 통지 안에서 행을 다시 만들지 않는다(Auto는 지연).
    if (binding.execution == ViewModelExecution::Immediate) {
        return fail(WidgetCompileDiagnosticCode::BindingInvalid, ErrorCode::InvalidArgument);
    }

    compiled.execution = binding.execution == ViewModelExecution::Auto ? ViewModelExecution::Delayed
                                                                       : binding.execution;
    compiled.collection = true;
    compiled.forward = WidgetPropertyAccess{};
    CompiledViewModelListItems items(view.listItems.GetAllocator());
    items.node = node;
    TypeId current = element;
    for (usize depth = 0; current != TypeId{} && depth < MaxListItemTypeChain; ++depth) {
        if (auto pushed = items.types.TryPushBack(current); !pushed) {
            return pushed;
        }

        auto lease = registry.Types().Acquire(current);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        current = lease.Value().Schema().baseType;
    }

    // 상한을 넘는 사슬은 깨진 스키마(순환)다 — 잘린 사슬을 싣지 않고 Compile을 실패시킨다(진단
    // RUI1012, 오류 CorruptData).
    if (current != TypeId{}) {
        return fail(WidgetCompileDiagnosticCode::BindingInvalid, ErrorCode::CorruptData);
    }

    if (auto reserved = view.listItems.TryEnsureCapacity(view.listItems.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto stored = view.bindings.TryPushBack(compiled); !stored) {
        return stored;
    }

    (void)view.listItems.TryPushBack(Move(items));
    return Result<void>::Success();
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

// 생성 방식 자료를 검사한다(53.5.1절 10항): GlobalCollection은 빈 이름, PropertyPath는 빈 경로,
// Resolver는 빈 클래스·Abstract 클래스·해석기가 아닌 클래스를 거절한다.
Result<void> CheckViewModelCreationData(const WidgetExtensionCompileContext& context,
                                        const ViewModelDefinition& definition) noexcept {
    switch (definition.creation) {
    case ViewModelCreation::Manual:
    case ViewModelCreation::CreateInstance:
    case ViewModelCreation::Context:
        return Result<void>::Success();
    case ViewModelCreation::GlobalCollection:
        return definition.collectionName.IsEmpty()
                   ? Result<void>::Failure(ErrorCode::InvalidArgument)
                   : Result<void>::Success();
    case ViewModelCreation::PropertyPath:
        return definition.path.IsEmpty() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                         : Result<void>::Success();
    case ViewModelCreation::Resolver:
        break;
    }

    if (definition.creation != ViewModelCreation::Resolver) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (definition.resolver.Id() == TypeId{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto resolver = context.source.Types().Acquire(definition.resolver.Id());
    if (!resolver) {
        return Result<void>::Failure(resolver.Error());
    }

    if (!resolver.Value().IsA(GeneratedType<ViewModelResolver>::Id())) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    if ((resolver.Value().Schema().flags & static_cast<uint32>(TypeFlags::Abstract)) != 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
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

        // 생성 방식 자료를 본다(53.5.1절 10항). 경로 단계의 형식 검사는 UH1c다.
        if (auto checked = CheckViewModelCreationData(context, definition); !checked) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        checked.Error(), definition.id);
        }

        // CreateInstance는 Construct마다 만들 수 있는 클래스여야 한다(Abstract면 만들 수 없다).
        const bool abstract =
            (type.Value().Schema().flags & static_cast<uint32>(TypeFlags::Abstract)) != 0;
        if (definition.creation == ViewModelCreation::CreateInstance && abstract) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        ErrorCode::Unsupported, definition.id);
        }

        // CreateInstance는 선택이 아니다 — 만들지 못하면 결합이 null Warning을 낸다(UE 컴파일러
        // ensure(bIsOptional == false), 53.5.4절 5항).
        if (definition.creation == ViewModelCreation::CreateInstance && definition.optional) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        ErrorCode::InvalidArgument, definition.id);
        }

        // 이름은 CreateInstance 객체 이름으로도 쓴다(이름 구성 요소 규칙).
        if (auto valid = ValidateNameComponent(definition.name.View(), context.allocator); !valid) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::ViewModelDefinitionInvalid,
                                        valid.Error(), definition.id);
        }

        CompiledViewModelDefinition compiled(context.allocator);
        Result<void> copied = compiled.name.TryAssign(definition.name.View());
        if (copied) {
            copied = compiled.collectionName.TryAssign(definition.collectionName.View());
        }

        if (copied) {
            copied = compiled.path.TryAppend(definition.path.View());
        }

        if (!copied) {
            return ViewModelCompileResult::Failure(copied.Error());
        }

        compiled.id = definition.id;
        compiled.type = definition.type;
        compiled.creation = definition.creation;
        // 수동 소스는 늘 선택이다(UE MVVMViewBlueprintCompiler.cpp 2781–2785행).
        // 문맥 소스는 늘 선택이고 설정할 수 없다(UE IsParentContextReference — 53.5.1절 2항).
        const bool manual = definition.creation == ViewModelCreation::Manual;
        const bool context = definition.creation == ViewModelCreation::Context;
        compiled.optional = definition.optional || manual || context;
        compiled.settable = (definition.settable || manual) && !context;
        compiled.followCollection = definition.creation == ViewModelCreation::GlobalCollection &&
                                    definition.followCollection;
        compiled.resolver = definition.creation == ViewModelCreation::Resolver
                                ? definition.resolver.Id()
                                : TypeId{};
        auto stored = view.definitions.TryPushBack(Move(compiled));
        if (!stored) {
            return ViewModelCompileResult::Failure(stored.Error());
        }
    }

    return ViewModelCompileResult::Success({});
}

// 결합·변환 인자 소스의 시작 클래스와 소스 칸 번호다(53.5.1절 4항 — 정의는 정의 번호, 위젯은
// 노드 칸 번호, 자기 소스는 컨트롤러). 소스가 없으면 RUI1014다.
Result<void> ResolveViewModelSourceStart(const WidgetExtensionCompileContext& context,
                                         ViewModelViewData& view, ViewModelSourceKind kind,
                                         Guid source, TypeId& type, usize& slot,
                                         WidgetCompileDiagnosticCode& code) noexcept {
    code = WidgetCompileDiagnosticCode::None;
    type = context.controller;
    slot = 0;
    if (kind == ViewModelSourceKind::Definition) {
        for (usize index = 0; index < view.definitions.Size(); ++index) {
            if (view.definitions[index].id == source) {
                slot = index;
                type = view.definitions[index].type;
                return Result<void>::Success();
            }
        }

        code = WidgetCompileDiagnosticCode::ViewModelSourceMissing;
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (kind != ViewModelSourceKind::Widget) {
        return Result<void>::Success();
    }

    const auto* node = context.nodes.Find(source);
    if (!node) {
        code = WidgetCompileDiagnosticCode::ViewModelSourceMissing;
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto found = ViewModelNodeSlot(view.nodes, *node);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    slot = found.Value();
    type = context.nodeTypes[*node];
    return Result<void>::Success();
}

// 객체 참조 단계를 따라 끝 클래스를 type에 정한다(53.5.3절 6항): 단계 필드가 있고(RUI1002), 객체
// 참조이며(RUI1003), notify면 Notify다(RUI1015). 빈 칸 뒤의 값과 상한 넘침은 RUI1012다. 단계는 out
// 앞 length칸에 쓴다(빈 칸은 뺀다).
Result<void> FollowViewModelSourcePath(const WidgetExtensionCompileContext& context,
                                       Span<const Guid> path, bool notify, TypeId& type,
                                       Guid (&out)[MaxViewModelSourcePath], usize& length,
                                       WidgetCompileDiagnosticCode& code) noexcept {
    code = WidgetCompileDiagnosticCode::None;
    length = 0;
    bool ended = false;
    for (const Guid& hop : path) {
        if (hop == Guid{}) {
            ended = true;
            continue;
        }

        if (ended || length == MaxViewModelSourcePath) {
            code = WidgetCompileDiagnosticCode::BindingInvalid;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto lease = context.source.Types().Acquire(type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const usize index = lease.Value().FieldIndex(hop);
        if (index == TypeLease::NoField) {
            code = WidgetCompileDiagnosticCode::BindingFieldMissing;
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const ValueType& value = lease.Value().Schema().fields[index].value;
        if (value.kind != ValueKind::ObjectReference &&
            value.kind != ValueKind::WeakObjectReference) {
            code = WidgetCompileDiagnosticCode::BindingTypeMismatch;
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        if (notify && lease.Value().NotifyIndex(hop) == NotifyIndexNone) {
            code = WidgetCompileDiagnosticCode::ViewModelNotifyMissing;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        out[length++] = hop;
        type = value.type;
    }

    return Result<void>::Success();
}

// 변환 함수의 매개변수·반환으로 받는 단일 값 칸인지다(53.5.3절 7항 — struct·컨테이너는 결합 값
// 경로가 아직 다루지 않는다).
bool ViewModelConversionSlot(const ParameterSchema& slot) noexcept {
    if ((slot.flags & static_cast<uint32>(ParameterFlags::ObjectHandle)) != 0) {
        return false;
    }

    switch (slot.value.kind) {
    case ValueKind::Opaque:
    case ValueKind::Struct:
    case ValueKind::Array:
    case ValueKind::Optional:
    case ValueKind::Map:
    case ValueKind::Set:
    case ValueKind::StaticArray:
    case ValueKind::InstancedStruct:
    case ValueKind::PropertyBag:
        return false;
    default:
        return true;
    }
}

// 결합 변환으로 쓸 수 있는 함수인지다(53.5.3절 7항): 반환 값 하나(Result 아님)의 Pure 함수이고,
// 정적이면 ViewModelConversionLibrary 파생이 선언했고, 멤버면 Const이며 컨트롤러가 선언 클래스의
// 파생이다. 매개변수·반환은 단일 값이다.
bool ViewModelConversionAllowed(const WidgetExtensionCompileContext& context,
                                const FunctionHandle& function) noexcept {
    const FunctionSchema& schema = function.Schema();
    const auto has = [&schema](FunctionFlags flag) noexcept {
        return (schema.flags & static_cast<uint32>(flag)) != 0;
    };

    if (!has(FunctionFlags::Pure) || has(FunctionFlags::ReturnsResult) ||
        !ViewModelConversionSlot(schema.result)) {
        return false;
    }

    for (const auto& parameter : schema.parameters) {
        if (!ViewModelConversionSlot(parameter)) {
            return false;
        }
    }

    if (has(FunctionFlags::Static)) {
        return function.Owner().IsA(GeneratedType<ViewModelConversionLibrary>::Id());
    }

    if (!has(FunctionFlags::Const) || context.controller == TypeId{}) {
        return false;
    }

    auto controller = context.source.Types().Acquire(context.controller);
    return controller && controller.Value().IsA(function.Owner().Id());
}

// 상수 인자 텍스트를 매개변수 형식 type으로 읽는다(ReflectionText 단일 값 표기 — 53.5.3절 7항).
// 표기가 맞지 않으면 false다.
Result<bool> ParseViewModelConstant(const WidgetExtensionCompileContext& context,
                                    const ValueType& type, StringView text,
                                    FieldValue& out) noexcept {
    TypeLease enumLease;
    TextScalarType scalar{type, nullptr};
    if (type.kind == ValueKind::Enum) {
        auto lease = context.source.Types().AcquireValueType(type.type, TypeKind::Enum);
        if (!lease) {
            return Result<bool>::Failure(lease.Error());
        }

        enumLease = Move(lease.Value());
        scalar.enumSchema = &enumLease.Enum();
    }

    const TextCodecOptions options;
    TextDiagnostics diagnostics(context.allocator);
    TextCodecContext codec(context.source.Types(), options, diagnostics, context.allocator);
    return ParseTextScalar(codec, scalar, text, TextSource{}, StringView{}, out);
}

// 결합 binding의 변환을 검사해 view.conversions에 더한다(53.5.3절 7항). 실패하면 code에 진단 코드를
// 적는다. 경로 인자(상수가 아닌 인자) 수를 paths에 쓴다.
Result<void> AppendViewModelConversion(const WidgetExtensionCompileContext& context,
                                       ViewModelViewData& view, const ViewModelBinding& binding,
                                       const ViewModelConversion& conversion,
                                       const TypeLease& target, usize& paths,
                                       WidgetCompileDiagnosticCode& code) noexcept {
    constexpr auto Invalid = WidgetCompileDiagnosticCode::ViewModelConversionInvalid;
    const auto fail = [&code](WidgetCompileDiagnosticCode reason, ErrorCode error) noexcept {
        code = reason;
        return Result<void>::Failure(error);
    };

    code = WidgetCompileDiagnosticCode::None;
    paths = 0;
    // → 소스 쪽 변환은 아직 없다(UE MVVMViewBlueprintCompiler.cpp 797–799행은 양방향을 거절한다).
    if (binding.mode == ViewModelBindingMode::TwoWay ||
        binding.mode == ViewModelBindingMode::OneWayToSource) {
        return fail(Invalid, ErrorCode::InvalidArgument);
    }

    auto& types = context.source.Types();
    auto function = types.FindFunction(conversion.owner, conversion.function);
    if (!function) {
        if (function.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(function.Error());
        }

        return fail(Invalid, ErrorCode::NotFound);
    }

    if (!ViewModelConversionAllowed(context, function.Value())) {
        return fail(Invalid, ErrorCode::Unsupported);
    }

    const FunctionSchema& schema = function.Value().Schema();
    if (conversion.arguments.Size() != schema.parameters.Size()) {
        return fail(Invalid, ErrorCode::InvalidArgument);
    }

    const usize to = target.FieldIndex(binding.targetField);
    if (to == TypeLease::NoField) {
        return fail(WidgetCompileDiagnosticCode::BindingFieldMissing, ErrorCode::NotFound);
    }

    const ValueType& targetValue = target.Schema().fields[to].value;
    if (targetValue.kind != schema.result.value.kind ||
        targetValue.type != schema.result.value.type) {
        return fail(Invalid, ErrorCode::TypeMismatch);
    }

    CompiledViewModelConversion compiled(context.allocator);
    compiled.owner = conversion.owner;
    compiled.function = conversion.function;
    compiled.member = (schema.flags & static_cast<uint32>(FunctionFlags::Static)) == 0;
    if (auto reserved = compiled.arguments.TryEnsureCapacity(schema.parameters.Size()); !reserved) {
        return reserved;
    }

    const bool notify = binding.mode != ViewModelBindingMode::OneTime;
    for (usize index = 0; index < schema.parameters.Size(); ++index) {
        const auto& argument = conversion.arguments[index];
        const ValueType& parameter = schema.parameters[index].value;
        CompiledViewModelConversionArgument out(context.allocator);
        if (argument.constant) {
            auto parsed = ParseViewModelConstant(context, parameter, argument.constantText.View(),
                                                 out.constantValue);
            if (!parsed) {
                return Result<void>::Failure(parsed.Error());
            }

            if (!parsed.Value()) {
                return fail(Invalid, ErrorCode::TypeMismatch);
            }

            out.constant = true;
        } else {
            TypeId type;
            if (auto started = ResolveViewModelSourceStart(context, view, argument.sourceKind,
                                                           argument.source, type, out.source, code);
                !started) {
                return started;
            }

            if (auto followed =
                    FollowViewModelSourcePath(context, argument.sourcePath.View(), notify, type,
                                              out.path, out.pathLength, code);
                !followed) {
                return followed;
            }

            auto end = types.Acquire(type);
            if (!end) {
                return Result<void>::Failure(end.Error());
            }

            const usize from = end.Value().FieldIndex(argument.sourceField);
            if (from == TypeLease::NoField) {
                return fail(WidgetCompileDiagnosticCode::BindingFieldMissing, ErrorCode::NotFound);
            }

            const ValueType& value = end.Value().Schema().fields[from].value;
            if (value.kind != parameter.kind || value.type != parameter.type) {
                return fail(Invalid, ErrorCode::TypeMismatch);
            }

            const auto* ops = end.Value().FieldOps(from);
            if (!ops || !ops->read) {
                return fail(WidgetCompileDiagnosticCode::BindingInvalid, ErrorCode::Unsupported);
            }

            if (notify && end.Value().NotifyIndex(argument.sourceField) == NotifyIndexNone) {
                return fail(WidgetCompileDiagnosticCode::ViewModelNotifyMissing,
                            ErrorCode::InvalidArgument);
            }

            out.kind = argument.sourceKind;
            out.field = argument.sourceField;
            ++paths;
        }

        if (auto stored = compiled.arguments.TryPushBack(Move(out)); !stored) {
            return stored;
        }
    }

    return view.conversions.TryPushBack(Move(compiled));
}

// conversion의 깊은 사본을 copy에 만든다(copy는 비어 있는 값이다).
Result<void> CopyViewModelConversion(const ViewModelConversion& conversion,
                                     ViewModelConversion& copy) noexcept {
    copy.binding = conversion.binding;
    copy.owner = conversion.owner;
    copy.function = conversion.function;
    auto& allocator = copy.arguments.GetAllocator();
    for (const auto& argument : conversion.arguments) {
        ViewModelConversionArgument item(allocator);
        item.sourceKind = argument.sourceKind;
        item.source = argument.source;
        item.sourceField = argument.sourceField;
        item.constant = argument.constant;
        Result<void> copied = item.sourcePath.TryAppend(argument.sourcePath.View());
        if (copied) {
            copied = item.constantText.TryAssign(argument.constantText.View());
        }

        if (copied) {
            copied = copy.arguments.TryPushBack(Move(item));
        }

        if (!copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

// 결합 id의 변환이다(없으면 nullptr).
const ViewModelConversion* FindViewModelConversion(Span<const ViewModelConversion> conversions,
                                                   Guid binding) noexcept {
    for (const auto& conversion : conversions) {
        if (conversion.binding == binding) {
            return &conversion;
        }
    }

    return nullptr;
}

} // namespace

ViewModelAssetData::ViewModelAssetData(Allocator& allocator) noexcept
    : WidgetAssetExtension(allocator), definitions_(allocator), bindings_(allocator),
      conversions_(allocator) {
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
    copy.followCollection = definition.followCollection;
    copy.resolver = definition.resolver;
    Result<void> copied = copy.collectionName.TryAssign(definition.collectionName.View());
    if (copied) {
        copied = copy.path.TryAppend(definition.path.View());
    }

    if (!copied) {
        return copied;
    }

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

Result<void> ViewModelAssetData::AddConversion(const ViewModelConversion& conversion) noexcept {
    if (conversion.binding == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindViewModelConversion(conversions_.View(), conversion.binding) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ViewModelConversion copy(conversions_.GetAllocator());
    if (auto copied = CopyViewModelConversion(conversion, copy); !copied) {
        return copied;
    }

    return conversions_.TryPushBack(Move(copy));
}

Span<const ViewModelBinding> ViewModelAssetData::Bindings() const noexcept {
    return bindings_.View();
}

Span<const ViewModelConversion> ViewModelAssetData::Conversions() const noexcept {
    return conversions_.View();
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
    // 사슬 자료를 부모 먼저 모은다(정의는 바로 검사하고, 결합·변환은 정의가 다 모인 뒤 푼다).
    Array<ViewModelBinding> bindings(allocator);
    Array<ViewModelConversion> conversions(allocator);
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

        // 결합 하나에 변환은 하나다(사슬 전체 — 53.5.3절 7항).
        for (const auto& conversion : level.conversions_) {
            if (FindViewModelConversion(conversions.View(), conversion.binding) != nullptr) {
                return ViewModelCompileFail(context.diagnostic,
                                            WidgetCompileDiagnosticCode::BindingInvalid,
                                            ErrorCode::AlreadyExists);
            }

            ViewModelConversion copy(allocator);
            Result<void> kept = CopyViewModelConversion(conversion, copy);
            if (kept) {
                kept = conversions.TryPushBack(Move(copy));
            }

            if (!kept) {
                return ViewModelCompileResult::Failure(kept.Error());
            }
        }
    }

    // 변환이 가리키는 결합이 있어야 한다(RUI1012).
    for (const auto& conversion : conversions) {
        bool found = false;
        for (const auto& binding : bindings) {
            found = found || binding.id == conversion.binding;
        }

        if (!found) {
            return ViewModelCompileFail(context.diagnostic,
                                        WidgetCompileDiagnosticCode::BindingInvalid,
                                        ErrorCode::NotFound);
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
        // Auto는 구독하는 통지 필드 수로 푼다(53.5.2절 8항 — UE MVVMViewClass.cpp 480행). 변환이
        // 없는 결합은 소스 필드 하나만 구독하므로 즉시다(변환은 아래에서 경로 인자 수로 푼다).
        switch (binding.execution) {
        case ViewModelExecution::Immediate:
        case ViewModelExecution::Delayed:
        case ViewModelExecution::Tick:
            compiled.execution = binding.execution;
            break;
        case ViewModelExecution::Auto:
            compiled.execution = ViewModelExecution::Immediate;
            break;
        default:
            return ViewModelCompileFail(
                context.diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                ErrorCode::InvalidArgument, binding.widget, binding.targetField);
        }

        const ViewModelConversion* conversion =
            FindViewModelConversion(conversions.View(), binding.id);
        TypeId sourceType = context.controller;
        if (conversion != nullptr) {
            // 변환이 소스를 대신한다 — 결합 자기 소스 필드·경로는 비어 있어야 한다(53.5.3절 7항).
            bool pathSet = false;
            for (const Guid& hop : binding.sourcePath) {
                pathSet = pathSet || hop != Guid{};
            }

            if (binding.sourceField != Guid{} || pathSet) {
                return ViewModelCompileFail(
                    context.diagnostic, WidgetCompileDiagnosticCode::BindingInvalid,
                    ErrorCode::InvalidArgument, binding.widget, binding.targetField);
            }
        } else {
            WidgetCompileDiagnosticCode startReason = WidgetCompileDiagnosticCode::None;
            Result<void> started =
                ResolveViewModelSourceStart(context, view, binding.sourceKind, binding.source,
                                            sourceType, compiled.source, startReason);
            if (started) {
                // 한 번 결합이 아니면 경로 단계도 Notify다(53.5.3절 6항).
                started = FollowViewModelSourcePath(
                    context, Span<const Guid>(binding.sourcePath, MaxViewModelSourcePath),
                    binding.mode != ViewModelBindingMode::OneTime, sourceType, compiled.sourcePath,
                    compiled.sourcePathLength, startReason);
            }

            if (!started) {
                return ViewModelCompileFail(context.diagnostic, startReason, started.Error(),
                                            binding.widget, binding.targetField);
            }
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

        auto targetLease = context.source.Types().Acquire(context.nodeTypes[*target]);
        if (!targetLease) {
            return ViewModelCompileResult::Failure(targetLease.Error());
        }

        if (conversion != nullptr) {
            usize paths = 0;
            WidgetCompileDiagnosticCode conversionReason = WidgetCompileDiagnosticCode::None;
            Result<void> converted = AppendViewModelConversion(
                context, view, binding, *conversion, targetLease.Value(), paths, conversionReason);
            if (converted) {
                auto forward = ResolveWidgetProperty(targetLease.Value(), binding.targetField);
                if (forward) {
                    compiled.forward = forward.Value();
                } else {
                    conversionReason = WidgetCompileDiagnosticCode::BindingInvalid;
                    converted = Result<void>::Failure(forward.Error());
                }
            }

            if (!converted) {
                return ViewModelCompileFail(context.diagnostic, conversionReason, converted.Error(),
                                            binding.widget, binding.targetField);
            }

            // 경로 인자가 둘 이상이면 한 결합이 통지 여럿을 받아 Auto는 지연이다(53.5.3절 7항).
            if (binding.execution == ViewModelExecution::Auto && paths >= 2) {
                compiled.execution = ViewModelExecution::Delayed;
            }

            compiled.conversion = view.conversions.Size() - 1;
            auto stored = view.bindings.TryPushBack(compiled);
            if (!stored) {
                return ViewModelCompileResult::Failure(stored.Error());
            }

            continue;
        }

        auto sourceLease = context.source.Types().Acquire(sourceType);
        if (!sourceLease) {
            return ViewModelCompileResult::Failure(sourceLease.Error());
        }

        // 목록 items 대상은 객체 배열 결합이다(53.7.4절 6항 b).
        if (IsListItemsTarget(targetLease.Value(), binding.targetField)) {
            WidgetCompileDiagnosticCode itemsReason = WidgetCompileDiagnosticCode::None;
            auto items = AppendListItemsBinding(context.source, view, sourceLease.Value(), binding,
                                                *target, compiled, itemsReason);
            if (!items) {
                return ViewModelCompileFail(context.diagnostic, itemsReason, items.Error(),
                                            binding.widget, binding.targetField);
            }

            continue;
        }

        WidgetCompileDiagnosticCode reason = WidgetCompileDiagnosticCode::None;
        // 색·여백은 칸 넷짜리 struct 결합이다(53.7.5절 6항 c).
        if (IsViewModelVectorBinding(sourceLease.Value(), binding.sourceField, targetLease.Value(),
                                     binding.targetField)) {
            auto resolved = ResolveViewModelVectorBinding(sourceLease.Value(), targetLease.Value(),
                                                          binding, compiled.vector, reason);
            if (!resolved) {
                return ViewModelCompileFail(context.diagnostic, reason, resolved.Error(),
                                            binding.widget, binding.targetField);
            }

            if (auto stored = view.bindings.TryPushBack(compiled); !stored) {
                return ViewModelCompileResult::Failure(stored.Error());
            }

            continue;
        }

        auto accessor = ValidateWidgetPropertyBinding(sourceLease.Value(), targetLease.Value(),
                                                      binding.sourceField, binding.targetField,
                                                      binding.mode, reason);
        if (!accessor) {
            return ViewModelCompileFail(context.diagnostic, reason, accessor.Error(),
                                        binding.widget, binding.targetField);
        }

        compiled.forward = accessor.Value();
        const bool writesSource = binding.mode == ViewModelBindingMode::TwoWay ||
                                  binding.mode == ViewModelBindingMode::OneWayToSource;
        if (writesSource && sourceLease.Value().IsNativeA(NativeTypeKey<Widget>())) {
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
