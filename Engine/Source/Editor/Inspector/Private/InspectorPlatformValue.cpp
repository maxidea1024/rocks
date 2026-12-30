#include "InspectorPlatformValue.h"

#include <AssetRuntime/PerPlatformBool.generated.h>
#include <AssetRuntime/PerPlatformBool.h>
#include <AssetRuntime/PerPlatformFloat.generated.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <AssetRuntime/PerPlatformInt32.generated.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <Base/InitializerList.h>
#include <Meta/EditorMetadata.h>
#include <Meta/GeneratedType.h>

namespace rocks::editor {

namespace {

// 세 struct가 함께 쓰는 필드 이름이다.
constexpr StringView PlatformDefaultField = "defaultValue";
constexpr StringView PlatformOverridesField = "perPlatform";

bool IsPlatformType(ValueType type) noexcept {
    if (type.kind != ValueKind::Struct) {
        return false;
    }

    for (const TypeId id :
         {GeneratedType<PerPlatformFloat>::Id(), GeneratedType<PerPlatformInt32>::Id(),
          GeneratedType<PerPlatformBool>::Id()}) {
        if (type.type == id) {
            return true;
        }
    }

    return false;
}

} // namespace

bool FindPlatformFields(ValueType type, StructView view, InspectorPlatformFields& out) noexcept {
    if (!IsPlatformType(type) || view.IsEmpty()) {
        return false;
    }

    out = InspectorPlatformFields{};
    for (const FieldSchema& field : view.Schema().fields) {
        const Span<const char> tool = EffectiveToolName(field);
        const StringView name(tool.Data(), tool.Size());
        if (name == PlatformDefaultField) {
            out.defaultValue = &field;
        } else if (name == PlatformOverridesField && field.value.kind == ValueKind::Map &&
                   field.key.kind == ValueKind::Name) {
            out.overrides = &field;
        }
    }

    return out.defaultValue != nullptr && out.overrides != nullptr;
}

} // namespace rocks::editor
