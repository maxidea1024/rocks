#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/TemporaryRegistryBinder.h>
#include <ScriptGame/ScriptProgramHost.h>
#include <ScriptWorld/ScriptSession.h>

// 임시 Registry의 Sparks 묶기다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절, 처음 설계는
// 38-EI6f3b.ko.md 32.129절 b2-D6).
namespace rocks {

class ObjectRegistry;
class ScriptProgram;
class TypeRegistry;

// TemporaryRegistryBinder 구현이다. Sparks 클래스를 TypeRegistry에 등록하는 쪽(게임
// ScriptGameSubsystem, 셸, 쿠킹)이 하나 만들어 그 TypeRegistry에 건다. Bind마다 host의 지금
// 프로그램 세대를 빌린 합류 host를 만들어 임시 Registry에 묶고(편집 모드 — 실행 없음), Release가
// 풀고 닫는다. 여러 Registry를 함께 묶을 수 있다(레벨 쿠킹 안의 prefab 펼치기).
//
// 사용 예(게임 — 링크 문맥은 host session이 묶인 World):
//   ScriptRegistryBinder binder(allocator, types);
//   if (auto set = binder.Install(); !set) { return set; }
//   (void)binder.SetHost(&host);
//
// 사용 예(셸·쿠킹 — World 없는 링크 문맥):
//   ScriptRegistryContext context{nullptr, &tags, settings};
//   ScriptRegistryBinder binder(allocator, types, context);
//
// 실패 규칙(Bind): 묶는 스레드가 아님 WrongContext, 이미 묶은 Registry InvalidArgument, 다른
// TypeRegistry의 Registry InvalidArgument(모두 Error 로그), 할당 실패 OutOfMemory. host가 없거나
// 프로그램 링크가 거부되면 묶지 않은 채 성공이다(Sparks 객체를 만들 때 실패한다. 링크 거부 원인은
// host 세대마다 Error 한 번).
//
// 수명: types·host·context의 사전·설정은 이 객체보다 오래 산다. 묶인 Registry가 남은 채 소멸하면
// Fatal이다. 만든 스레드(types의 소유 스레드) 전용이고, Bind와 Release만 SetBindThread로 정한
// 스레드에서 부른다. 두 스레드가 동시에 쓰지 않는다.
class ROCKS_SCRIPTGAME_API ScriptRegistryBinder final : public TemporaryRegistryBinder {
public:
    // 링크 문맥은 Bind할 때 host session이 묶인 World다(태그·설정·창 액션 사전을 그 World에서
    // 빌린다). World가 없으면 묶지 않은 성공이다(그 사유를 Error로 한 번).
    ScriptRegistryBinder(Allocator& allocator, TypeRegistry& types) noexcept;
    // 링크 문맥은 context다. World를 주면 안 된다(Error 로그 뒤 모든 Bind가 InvalidArgument).
    ScriptRegistryBinder(Allocator& allocator, TypeRegistry& types,
                         const ScriptRegistryContext& context) noexcept;
    // Install한 것이면 types에서 뗀다.
    ~ScriptRegistryBinder() override;

    ScriptRegistryBinder(const ScriptRegistryBinder&) = delete;
    ScriptRegistryBinder& operator=(const ScriptRegistryBinder&) = delete;

    // types에 이 binder를 건다. 오류: TypeRegistry::SetTemporaryRegistryBinder의 오류(다른 binder가
    // 걸려 있음 AlreadyExists — 한 TypeRegistry에 Sparks 프로그램이 둘이다).
    Result<void> Install() noexcept;

    // host를 바꾼다. null이면 프로그램이 없다. 다시 세우기는 SetHost(nullptr) → 옛 host Close → 새
    // host Open → SetHost(새 host) 순이다. 묶인 Registry가 있으면 Error 로그와
    // InvalidArgument다(옛 host를 닫으면 안 된다).
    Result<void> SetHost(ScriptProgramHost* host) noexcept;

    // Bind와 Release를 부를 스레드를 정한다(기본은 만든 스레드 — 에디터 에셋 원천은 준비 스레드,
    // 54.6절 11b-D5). 번호는 platform::CurrentThreadId의 것이다. 만든 스레드에서, 그 스레드가 쉬는
    // 동안 부른다. 묶인 Registry가 있으면 Error 로그와 InvalidArgument다.
    Result<void> SetBindThread(uint64 thread) noexcept;

    ScriptProgramHost* Host() const noexcept {
        return host_;
    }

    // Bind가 성공하고 Release되지 않은 Registry 수다(묶지 않은 성공 포함).
    usize BoundCount() const noexcept {
        return bindings_.Size();
    }

    Result<void> Bind(ObjectRegistry& registry) const noexcept override;

    // 실패(등록 해제 Busy 등)는 Error이고 묶인 채 남는다.
    void Release(ObjectRegistry& registry) const noexcept override;

private:
    struct Binding {
        ObjectRegistry* registry = nullptr;
        // 묶지 않은 성공이면 비었다.
        UniquePtr<ScriptProgramHost> joined;
    };

    usize Find(const ObjectRegistry& registry) const noexcept;
    // 묶지 않은 성공의 원인을 host 세대마다 한 번 Error로 남긴다.
    void ReportUnavailable(StringView reason) const noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    ScriptProgramHost* host_ = nullptr;
    ScriptRegistryContext context_{};
    // 링크 문맥을 host session의 World에서 얻는지다.
    bool fromWorld_ = false;
    // context에 World를 줬는지다(모든 Bind 거절).
    bool contextRefused_ = false;
    bool installed_ = false;
    // Bind와 Release를 부를 수 있는 스레드다(SetBindThread).
    uint64 bindThread_ = 0;
    // host의 session이 묶이지 않아 나눌 등록이 없을 때(쿠킹) 함께 묶인 Registry들이 나누는
    // 등록이다. 마지막 묶음이 풀리면 버린다. bindings_보다 오래 산다.
    mutable UniquePtr<ScriptTypeShare> share_;
    // 상태는 interface가 const라 mutable이다(TypeRegistry에는 const로 걸린다).
    mutable Array<Binding> bindings_;
    // 원인을 남긴 host 세대다(reportedAny_가 거짓이면 아직 없음).
    mutable const ScriptProgram* reported_ = nullptr;
    mutable bool reportedAny_ = false;
};

} // namespace rocks
