#pragma once

#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <ScriptDebug/ScriptDebugController.h>

// 실행 중인 World의 객체와 이름을 디버거에 보이는 쪽이다(Docs/Design/SparksDebugger.ko.md 4.5절,
// DB4). 엔진 클래스의 필드는 리플렉션으로 읽고, 바꾸기는 콘솔 `obj.set`과 같은 텍스트 대입을 쓴다.

namespace rocks {

class Engine;
class ObjectRegistry;
class ScriptRuntime;
class ScriptSession;
class TypeLease;

namespace script_debug_detail {

class FieldCollector;

} // namespace script_debug_detail

// 사용 예:
//   ScriptDebugObjects objects(allocator, engine, session);
//   controller.Bind(session.Runtime()->Session(), objects);
//
// 스레드: 묶인 World의 게임 스레드 전용이다. engine과 session은 이 객체보다 오래 산다.
class ROCKS_SCRIPTDEBUG_API ScriptDebugObjects final : public ScriptDebugHost {
public:
    ScriptDebugObjects(Allocator& allocator, Engine& engine, ScriptSession& session) noexcept;

    // ---- sparks::VmValueHost ----
    bool AppendReference(StringView type, uint64 handle, StringBuilderBase& out) noexcept override;
    bool AppendName(StringView type, uint64 value, StringBuilderBase& out) noexcept override;
    bool AppendAsset(uint64 low, uint64 high, StringBuilderBase& out) noexcept override;
    bool AppendText(uint64 value, StringBuilderBase& out) noexcept override;
    bool AppendEnumCase(StringView type, uint64 value, StringBuilderBase& out) noexcept override;
    bool FindEnumCase(StringView type, StringView name, uint64& value) noexcept override;

    // ---- ScriptDebugHost ----
    Result<void> Fields(const sparks::VmValueView& owner, StringView within, uint32 first,
                        uint32 count, Array<ScriptDebugField>& out) noexcept override;
    bool SetField(uint64 object, StringView path, StringView text,
                  StringBuilderBase& reason) noexcept override;
    void DescribeWorld(JsonWriter& writer) noexcept override;
    // 멈춰 있던 시간을 엔진의 다음 프레임 delta에서 뺀다.
    void OnResumed(uint64 stoppedNanoseconds) noexcept override;

private:
    friend class script_debug_detail::FieldCollector;

    // 묶인 World의 runtime이다(World 사이면 nullptr).
    ScriptRuntime* Bound() const noexcept;
    // `Door "FrontDoor"`처럼 객체를 적는다. 사라진 객체는 `<destroyed>`다.
    void AppendObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, StringBuilderBase& out) const noexcept;

    Allocator& allocator_;
    Engine& engine_;
    ScriptSession& session_;
};

} // namespace rocks
