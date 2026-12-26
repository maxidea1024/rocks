#include "StateTreeBindingCompiler.h"
#include "StateTreeEnumLabel.h"
#include "StateTreeLog.h"

#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <StateTree/StateTreeAnyEnum.generated.h>
#include <StateTree/StateTreeAnyEnum.h>

// enum 소스를 StateTreeAnyEnum 대상에 묶는 binding이다(UE FStateTreeCompiler의 AnyEnum 처리 —
// Docs/Design/StateTree 11.8절).
namespace rocks {

namespace {

// 값을 담는 멤버의 C++ 이름이다.
constexpr StringView StateTreeAnyEnumValueName = "value";

Guid AnyEnumValueField() noexcept {
    for (const FieldSchema& field : GeneratedType<StateTreeAnyEnum>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StateTreeAnyEnumValueName) {
            return field.id;
        }
    }

    platform::Fatal("StateTreeAnyEnum has no value");
}

} // namespace

bool StateTreeBindingCompiler::IsAnyEnum(const ValueLocation& location) noexcept {
    return !location.IsWholeValue() && location.Kind() == ValueKind::Struct &&
           location.TargetType() == GeneratedType<StateTreeAnyEnum>::Id();
}

Result<bool> StateTreeBindingCompiler::OpenAnyEnum(const BindingInput& binding, const Side& source,
                                                   StringView sourceText, Side& target,
                                                   PropertyCopyRules::Decision& decision) noexcept {
    using Opened = Result<bool>;
    const TypeId sourceType = source.location.TargetType();
    const auto* const stored =
        static_cast<const StateTreeAnyEnum*>(DefaultIn(target, target_.value));
    const Guid targetType = stored != nullptr ? stored->enumType : Guid{};
    if (targetType != sourceType) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Owner}: {Target} takes enum ({TargetEnum}), but {Source} "
                   "is enum ({SourceEnum})",
                   compiler_.AssetName(), target_.label.View(), PathText(target).View(),
                   StateTreeEnumLabel(types_, allocator_, targetType).View(), sourceText,
                   StateTreeEnumLabel(types_, allocator_, sourceType).View());
        compiler_.Fail(ErrorCode::TypeMismatch);
        return Opened::Success(false);
    }

    auto enumType = types_.AcquireValueType(sourceType, TypeKind::Enum);
    if (!enumType) {
        return Opened::Failure(enumType.Error());
    }

    // 대상을 value까지 잇는다(UE도 경로에 .Value를 붙인다). 풀린 경로라 늘어도 상한 안이다 — 등록한
    // struct의 깊이 상한이 StateTreeAnyEnum의 단계까지 센다.
    StateTreeBindingSegment segments[MaxPropertyPathSteps + 1];
    const usize count = binding.targetSegments.Size();
    for (usize index = 0; index < count; ++index) {
        segments[index] = binding.targetSegments[index];
    }

    segments[count].field = AnyEnumValueField();
    if (!ConvertPath(Span<const StateTreeBindingSegment>(segments, count + 1), target_.value,
                     target)) {
        return Opened::Success(false);
    }

    auto resolved = ResolveSide(target);
    if (!resolved || !resolved.Value()) {
        return resolved;
    }

    decision.compatible = true;
    decision.kind = PropertyCopyKind::Promote;
    decision.promoteFrom = enumType.Value().Enum().underlying;
    decision.promoteTo = ValueKind::Int64;
    return Opened::Success(true);
}

} // namespace rocks
