#include <Core/Text/Name.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompileTagLookup.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeTypeRegistry.h>

// 컴파일 태그 실행 조회다(Docs/Design/Plume/09-DataPorts/09.19-Pu8g2DebugDrawPort.ko.md 9.19.4절).
namespace rocks {

namespace {

bool CopyCompileTagValue(Span<const uint8> value, Span<uint8> out) noexcept {
    if (value.Size() != out.Size()) {
        return false;
    }

    platform::MemoryCopy(out.Data(), value.Data(), value.Size());
    return true;
}

} // namespace

Result<bool> PlumeFindCompileTag(const PlumeCompiledSystemData& data,
                                 const PlumeCompiledScriptData& script, StringView name,
                                 PlumeTypeId type, const PlumeParameterStore* users,
                                 Span<uint8> out) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || out.Size() != layout->valueBytes) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeCompiledTagData* found = nullptr;
    for (const PlumeCompiledTagData& tag : script.compileTags) {
        if (tag.type == type && tag.name.View() == name) {
            found = &tag;
            break;
        }
    }

    if (found == nullptr) {
        return Result<bool>::Success(false);
    }

    // 1. 값 byte.
    if (found->source.IsEmpty()) {
        return Result<bool>::Success(CopyCompileTagValue(found->value.View(), out));
    }

    // 2. 즉시 상수(이름은 UE FName처럼 대소문자 무시 — 즉시 상수 이름은 그렇게 겹치지 않는다).
    for (const PlumeLiveConstant& constant : data.liveConstants) {
        if (constant.type == type && NameTextEquals(constant.name.View(), found->source.View())) {
            return Result<bool>::Success(CopyCompileTagValue(constant.value.View(), out));
        }
    }

    // 3. User 값.
    if (users != nullptr) {
        auto index = users->FindIndex(found->source.View());
        if (index && users->TypeAt(index.Value()) == type) {
            return Result<bool>::Success(CopyCompileTagValue(users->ValueAt(index.Value()), out));
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks
