#include <PlumeCompiler/PlumeLiveConstantValues.h>

#include "PlumeCompilerLog.h"
#include "PlumeLiveConstantValuesRead.h"
#include <Base/InitializerList.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledFormat.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

namespace rocks {

namespace {

// 문자열·값 byte 정렬이다(결과 형식 공통 꼴 — 06.12.11 PU4e3).
constexpr usize LiveValuesAlignment = 4;

// 구역 원소 하나다: 이름, 타입, 기본값 byte, 값 byte 자리(format 안 offset).
struct LiveValuesElement {
    StringView name;
    PlumeTypeId type;
    Span<const uint8> defaultValue;
    usize valueOffset = 0;
};

Result<void> LiveValuesCorrupt(const char* cause) noexcept {
    Log::Error(LogPlumeCompiler, "Plume live constant values were not applied: {Cause}", cause);
    return Result<void>::Failure(ErrorCode::CorruptData);
}

// LiveConstants 구역을 읽는 cursor다. 첫 실패 원인을 남긴다.
struct LiveValuesCursor {
    explicit LiveValuesCursor(Span<const uint8> bytes) noexcept : reader(bytes) {
    }

    bool Fail(const char* why) noexcept {
        if (cause == nullptr) {
            cause = why;
        }

        reader.MarkFailed();
        return false;
    }

    bool U32(uint32& value) noexcept {
        value = reader.ReadU32LE();
        return !reader.Failed() || Fail("a value runs past the section");
    }

    // uint32 길이 + byte, 4 byte 정렬이다. at은 byte의 구역 안 자리다.
    bool Bytes(Span<const uint8>& out, usize& at) noexcept {
        uint32 length = 0;
        if (!U32(length)) {
            return false;
        }

        if (!reader.CanRead(length)) {
            return Fail("a length runs past the section");
        }

        at = reader.Position();
        out = reader.Take(length);
        const usize rest = reader.Position() % LiveValuesAlignment;
        if (rest == 0) {
            return true;
        }

        const Span<const uint8> padding = reader.Take(LiveValuesAlignment - rest);
        if (reader.Failed()) {
            return Fail("padding runs past the section");
        }

        for (const uint8 value : padding) {
            if (value != 0) {
                return Fail("a padding byte is not zero");
            }
        }

        return true;
    }

    bool Text(StringView& out) noexcept {
        Span<const uint8> bytes;
        usize at = 0;
        if (!Bytes(bytes, at)) {
            return false;
        }

        out = StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        return static_cast<bool>(out.ValidateUtf8()) || Fail("text is not UTF-8");
    }

    ByteReader reader;
    const char* cause = nullptr;
};

// 구역 원소를 모두 읽는다(꼴 검사). 읽지 못하면 cursor.cause가 원인이다.
Result<bool> LiveValuesRead(LiveValuesCursor& cursor, usize sectionOffset,
                            Array<LiveValuesElement>& elements) noexcept {
    uint32 count = 0;
    if (!cursor.U32(count)) {
        return Result<bool>::Success(false);
    }

    // 정규 꼴: 즉시 상수가 없으면 구역이 없다.
    if (count == 0) {
        return Result<bool>::Success(cursor.Fail("an empty section is present"));
    }

    for (uint32 index = 0; index < count; ++index) {
        LiveValuesElement element;
        StringView typeName;
        Span<const uint8> value;
        usize defaultAt = 0;
        usize valueAt = 0;
        if (!cursor.Text(element.name) || !cursor.Text(typeName) ||
            !cursor.Bytes(element.defaultValue, defaultAt) || !cursor.Bytes(value, valueAt)) {
            return Result<bool>::Success(false);
        }

        auto type = PlumeTypeRegistry::Find(typeName);
        if (!type) {
            return Result<bool>::Success(cursor.Fail("a type name is not registered"));
        }

        element.type = type.Value();
        const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(element.type);
        if (layout == nullptr || element.defaultValue.Size() != layout->valueBytes ||
            value.Size() != layout->valueBytes) {
            return Result<bool>::Success(
                cursor.Fail("a live constant value size does not match its type"));
        }

        for (const LiveValuesElement& earlier : elements) {
            if (NameTextEquals(earlier.name, element.name)) {
                return Result<bool>::Success(cursor.Fail("a live constant name appears twice"));
            }
        }

        element.valueOffset = sectionOffset + valueAt;
        if (!elements.TryPushBack(element)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!cursor.reader.AtEnd()) {
        return Result<bool>::Success(cursor.Fail("bytes remain after the live constants"));
    }

    return Result<bool>::Success(true);
}

bool LiveValuesAddMessage(Array<PlumeCompileMessage>& messages, PlumeCompileMessageCode code,
                          StringView subject) noexcept {
    PlumeCompileMessage message(messages.GetAllocator());
    message.severity = PlumeCompileMessageSeverity(code);
    message.code = code;
    return message.subject.TryAppend(subject) && messages.TryPushBack(Move(message));
}

// script가 즉시 상수 element를 근원으로 읽는가.
bool LiveValuesReads(const PlumeCompiledScriptData& script, uint32 element) noexcept {
    for (const PlumeCompiledUniformData& uniform : script.uniforms) {
        if (uniform.source.kind == PlumeUniformSourceKind::LiveConstant &&
            uniform.source.index == static_cast<int32>(element)) {
            return true;
        }
    }

    return false;
}

// 메시지 자리다: 즉시 상수 element를 근원으로 가진 첫 스크립트(ParameterLayouts 순서 — 시스템
// 생성·갱신, 활성 이미터의 입자 생성·갱신·처리기 스크립트)의 role과 이미터 id(06.12.11 PU4e5,
// 08.21.4절). 읽는 스크립트가
// 없으면 거짓이다(형식 모순 — 결합이 읽는 uniform에서만 즉시 상수를 만든다).
bool LiveValuesPlace(const PlumeCompiledSystemData& data, uint32 element,
                     PlumeCompileMessage& message) noexcept {
    for (const PlumeCompiledScriptData* script : {&data.systemSpawn, &data.systemUpdate}) {
        if (LiveValuesReads(*script, element)) {
            message.role = script->role;
            return true;
        }
    }

    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        if (!emitter.enabled) {
            continue;
        }

        for (const PlumeCompiledScriptData* script :
             {&emitter.particleSpawn, &emitter.particleUpdate}) {
            if (LiveValuesReads(*script, element)) {
                message.role = script->role;
                message.emitter = emitter.id;
                return true;
            }
        }

        // 처리기 스크립트도 즉시 상수를 읽는다(형식 6 — 08.21.4절).
        for (const PlumeCompiledScriptData& script : emitter.eventHandlerScripts) {
            if (LiveValuesReads(script, element)) {
                message.role = script.role;
                message.emitter = emitter.id;
                return true;
            }
        }

        // 단계 스크립트도 즉시 상수를 읽는다(형식 14 — 08.32.9.1절).
        for (const PlumeCompiledScriptData& script : emitter.simStageScripts) {
            if (LiveValuesReads(script, element)) {
                message.role = script.role;
                message.emitter = emitter.id;
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<void> ApplyPlumeLiveConstantValues(Span<uint8> format,
                                          Span<const PlumeCompileConstant> values,
                                          Array<PlumeCompileMessage>& messages) noexcept {
    return detail::ApplyPlumeLiveConstantValuesRead(format, values, nullptr, messages);
}

Result<void> detail::ApplyPlumeLiveConstantValuesRead(
    Span<uint8> format, Span<const PlumeCompileConstant> values,
    const PlumeCompiledSystemData* compiled, Array<PlumeCompileMessage>& messages) noexcept {
    if (auto registered = RegisterPlumeEngineTypes(); !registered) {
        return registered;
    }

    PlumeCompiledSections sections;
    if (auto framed =
            ReadPlumeCompiledSystem(Span<const uint8>(format.Data(), format.Size()), sections);
        !framed) {
        return framed;
    }

    const Span<const uint8> section = sections.Get(PlumeCompiledSection::LiveConstants);
    if (section.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize sectionOffset = static_cast<usize>(section.Data() - format.Data());
    Array<LiveValuesElement> elements(messages.GetAllocator());
    LiveValuesCursor cursor(section);
    auto read = LiveValuesRead(cursor, sectionOffset, elements);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!read.Value()) {
        return LiveValuesCorrupt(cursor.cause);
    }

    // 원소마다 입힐 byte를 정하고 메시지를 모은다(쓰기는 모두 정한 뒤 — 실패하면 그대로).
    Array<Span<const uint8>> chosen(messages.GetAllocator());
    Array<PlumeCompileMessage> added(messages.GetAllocator());
    // added[i]의 즉시 상수 원소 번호다.
    Array<uint32> addedElements(messages.GetAllocator());
    for (const LiveValuesElement& element : elements) {
        const usize addedBefore = added.Size();
        // UE OverrideModuleConstants.Find처럼 이름과 타입이 함께 같은 값을 찾는다(결합과 같다).
        const PlumeCompileConstant* matched = nullptr;
        bool otherType = false;
        for (const PlumeCompileConstant& value : values) {
            if (!NameTextEquals(value.name, element.name)) {
                continue;
            }

            if (value.type == element.type) {
                matched = &value;
                break;
            }

            otherType = true;
        }

        Span<const uint8> bytes = element.defaultValue;
        if (matched != nullptr && matched->value.Size() != element.defaultValue.Size()) {
            if (!LiveValuesAddMessage(added, PlumeCompileMessageCode::InvalidPinValue,
                                      element.name)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        } else if (matched != nullptr) {
            bytes = matched->value;
        } else if (otherType &&
                   !LiveValuesAddMessage(added, PlumeCompileMessageCode::LiveConstantTypeMismatch,
                                         element.name)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!chosen.TryPushBack(bytes) ||
            (added.Size() != addedBefore &&
             !addedElements.TryPushBack(static_cast<uint32>(chosen.Size() - 1)))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 메시지가 있을 때만 형식 전체를 읽어 자리를 정한다(읽기 실패는 쓰기 전 CorruptData — 읽기가
    // 원인 Error 로그를 남긴다).
    if (!added.IsEmpty()) {
        PlumeCompiledSystemData parsedData;
        if (compiled == nullptr) {
            if (auto parsed = ReadPlumeCompiledSystemData(
                    Span<const uint8>(format.Data(), format.Size()), parsedData);
                !parsed) {
                return parsed;
            }
        }

        const PlumeCompiledSystemData& data = compiled != nullptr ? *compiled : parsedData;
        for (usize index = 0; index < added.Size(); ++index) {
            if (!LiveValuesPlace(data, addedElements[index], added[index])) {
                return LiveValuesCorrupt("a live constant is not read by any script");
            }
        }
    }

    if (!messages.TryAppend(Move(added))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < elements.Size(); ++index) {
        const Span<const uint8> bytes = chosen[index];
        if (!bytes.IsEmpty()) {
            platform::MemoryMove(format.Data() + elements[index].valueOffset, bytes.Data(),
                                 bytes.Size());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
