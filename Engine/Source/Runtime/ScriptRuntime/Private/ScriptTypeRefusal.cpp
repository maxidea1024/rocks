#include "ScriptTypeRefusal.h"

namespace rocks::detail {

void AppendClassRefusal(StringBuilderBase& reason, StringView className, const TypeSchema& schema,
                        ErrorCode error, StringView what) noexcept {
    reason.AppendFormat("Sparks class '{}': the type registry refused {} ({})", className, what,
                        ErrorCodeName(error));
    if (error != ErrorCode::AlreadyExists) {
        return;
    }

    // 상속 필드가 앞부분이므로 뒤의 것이 이 클래스가 더한 이름이다.
    const Span<const FieldSchema> fields = schema.fields;
    for (usize added = 1; added < fields.Size(); ++added) {
        const Span<const char> name = EffectiveToolName(fields[added]);
        for (usize inherited = 0; inherited < added && name.Size() != 0; ++inherited) {
            const Span<const char> taken = EffectiveToolName(fields[inherited]);
            if (EqualsIgnoringAsciiCase(name, taken)) {
                reason.AppendFormat("; its member '{}' has the name of the inherited engine field "
                                    "'{}' (upper and lower case do not matter); rename the member",
                                    StringView(name.Data(), name.Size()),
                                    StringView(taken.Data(), taken.Size()));
                return;
            }
        }
    }
}

} // namespace rocks::detail
