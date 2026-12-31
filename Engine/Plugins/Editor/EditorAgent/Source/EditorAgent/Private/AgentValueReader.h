#pragma once

#include "AgentReferences.h"

#include <Core/Containers/Array.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Object/PropertyPath.h>
#include <World/World.h>

namespace rocks::editor {

// 객체의 값을 짧게 쓴다(Docs/Design/EditorAgent). 기본값과 다른 값만 `경로 값` 한 줄로 쓰는 것이
// 기본이다. 숫자만 든 작은 struct(벡터·색)는 `[x,y,z]`로, 회전은 `[pitch,yaw,roll]`(도)로 줄인다.
// AgentValueWriter가 같은 꼴을 되읽는다.
//
// 사용 예:
//   AgentValueReader reader(allocator, world, references);
//   reader.WriteChanged(component, out);          // 기본값과 다른 것만
//   reader.WritePath(component, "mesh", out);     // 하나만
//
// 게임 스레드 전용이다.
class AgentValueReader final {
public:
    // 객체 하나에 쓰는 글의 상한이다. 넘으면 자르고 자른 것을 알린다.
    static constexpr usize MaxObjectBytes = 16 * 1024;

    AgentValueReader(Allocator& allocator, World& world, AgentReferences& references) noexcept
        : allocator_(allocator), world_(world), references_(references) {
    }

    // 클래스 기본값과 다른 값을 쓴다.
    void WriteChanged(ObjectHandle object, StringBuilderBase& out) noexcept;
    // 모든 값을 쓴다.
    void WriteAll(ObjectHandle object, StringBuilderBase& out) noexcept;
    // path 값 하나를 쓴다. 없는 경로면 거짓이다(아무것도 쓰지 않는다).
    bool WritePath(ObjectHandle object, StringView path, StringBuilderBase& out) noexcept;

private:
    // object의 모든 값을 json으로 읽는다. 글로 쓸 수 없는 값이 있으면 거짓이다.
    bool Export(ObjectHandle object, JsonDocument& json) noexcept;
    void WriteLine(ObjectHandle object, StringView path, JsonValue value,
                   StringBuilderBase& out) noexcept;
    // 숫자만 든 struct를 선언 순서의 배열로 쓴다. 순서를 모르면 거짓이다(아무것도 쓰지 않는다).
    bool WriteNumbers(ObjectHandle object, StringView path, JsonValue value,
                      StringBuilderBase& out) noexcept;
    void WriteScalar(ObjectHandle object, const TypeLease& type, PropertyPath path, StringView text,
                     StringBuilderBase& out) noexcept;

    Allocator& allocator_;
    World& world_;
    AgentReferences& references_;
};

} // namespace rocks::editor
