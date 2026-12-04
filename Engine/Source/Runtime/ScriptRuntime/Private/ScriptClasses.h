#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeRegistry.h>
#include <SparksVm/VmSession.h>

// 등록한 Sparks 클래스의 기록이다(Docs/Design/ScriptRuntime.ko.md 10절 — EI2d2). TypeRegistry는
// 함수표의 `external` 포인터와 externalInstance context를 보관하므로 기록은 등록 동안 주소가
// 바뀌지 않는다(runtime이 UniquePtr로 쥔다).
namespace rocks {

class ScriptRuntime;

namespace detail {

struct ScriptClassRecord;

// 스크립트 필드 하나의 객체 밖 함수표와 그 context다(SR-D9).
struct ScriptFieldRecord {
    ScriptClassRecord* owner = nullptr;
    Guid id{};
    ValueKind kind = ValueKind::Opaque;
    sparks::VmFieldLocation location;
    RuntimeExternalFieldOps ops;
};

struct ScriptClassRecord {
    explicit ScriptClassRecord(Allocator& allocator) noexcept
        : name(allocator), toolName(allocator), fields(allocator), fieldOps(allocator),
          scriptFields(allocator), initial(allocator) {
    }

    ScriptRuntime* runtime = nullptr;
    const sparks::VmLinkedModule* module = nullptr;
    uint32 classIndex = sparks::NoBytecodeIndex;
    TypeId id{};
    TypeRegistrationToken token{};
    bool registered = false;
    // 캡처가 있으면 참(NeedsInit이면 거짓 — attach는 0 값, raw load는 Unsupported).
    bool captured = false;
    // 기반 사슬의 Sparks 필드 수(바뀐 필드 자리 — InstanceState::dirty).
    uint32 chainFields = 0;
    // 기반이 이 runtime의 Sparks 클래스면 그 기록(엔진 기반이면 null).
    ScriptClassRecord* base = nullptr;
    String name;
    String toolName;
    Array<FieldSchema> fields;
    Array<RuntimeFieldOps> fieldOps;
    Array<UniquePtr<ScriptFieldRecord>> scriptFields;
    sparks::VmInitialValues initial;
};

// 클래스 등록·instance hook·객체 밖 함수표의 구현이다(ScriptRuntime의 friend — ScriptClasses.cpp).
struct ScriptClassOps;

} // namespace detail

} // namespace rocks
