#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <ScriptRuntime/ScriptHost.h>
#include <SparksVm/VmSession.h>

namespace rocks {

// Sparks 실행의 한 묶음이다(Docs/Design/ScriptRuntime.ko.md SR-D2·4절 EI2b): host(ScriptHost),
// 링크한 모듈들, VM session을 가진다. ObjectRegistry 하나에 묶이고 **그 Registry보다 먼저
// 소멸한다** — session의 모든 Ref 값(instance 저장소·대기·연결)이 함께 사라진다(새 Registry가 같은
// slot· generation을 다시 쓰므로 옛 Ref가 남으면 다른 객체를 가리킨다). 편집기 World와 Tryout
// World는 이 묶음을 공유하지 않는다. Registry 소유 스레드에서만 쓴다.
//
// 사용 예:
//   ScriptRuntime runtime(allocator, registry, registry.OwnerAccess());
//   StringBuilder<256> reason(allocator);
//   auto linked = runtime.AddModule(bytecode, reason);   // bytecode는 runtime보다 오래 산다
//   auto called = runtime.Session().CallFunction(*linked.Value(), function, {}, {}, {});
class ROCKS_SCRIPTRUNTIME_API ScriptRuntime final {
public:
    ScriptRuntime(Allocator& allocator, ObjectRegistry& registry,
                  const ObjectAccessContext& access) noexcept;
    // session을 먼저 닫고(남은 instance Detach) 링크한 모듈을 놓는다.
    ~ScriptRuntime() noexcept;

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    ScriptHost& Host() noexcept {
        return host_;
    }

    sparks::VmSession& Session() noexcept {
        return session_;
    }

    // module(이 runtime보다 오래 산다)을 이 host로 링크하고, 그 모듈의 다른 모듈 참조를 그 모듈과
    // 지금까지 더한 모듈 안에서 풀고(앞선 모듈의 import는 바꾸지 않는다 — 나중 모듈을 import하는
    // 앞선 모듈은 지원하지 않는다), session 모듈 목록에 더한다. 결과는 링크한 모듈이다(runtime 수명
    // 동안 유효). 실패: 링크·풀기 거부는 그 오류와 reason(영어 한 줄), 같은 경로의 모듈
    // InvalidArgument, 할당 실패 OutOfMemory — 실패하면 아무것도 더하지 않는다.
    Result<const sparks::VmLinkedModule*> AddModule(const sparks::BytecodeModule& module,
                                                    StringBuilderBase& reason) noexcept;

private:
    Allocator* allocator_;
    ScriptHost host_;
    Array<UniquePtr<sparks::VmLinkedModule>> modules_;
    // 마지막 멤버라 먼저 소멸한다(모듈·host보다 먼저 — instance가 모듈을 가리킨다).
    sparks::VmSession session_;
};

} // namespace rocks
