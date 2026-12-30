#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>

// TypeRegistry 하나 위의 Sparks runtime들이 클래스 등록을 함께 쓰는 공유 객체다
// (Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.3절 g2-D1).
namespace rocks {

class ObjectRegistry;
class ScriptRuntime;
class TypeRegistry;

namespace detail {
struct ScriptClassOps;
struct ScriptClassRecord;
struct ScriptEnumRecord;
struct ScriptEventOps;
struct ScriptSharedModule;
struct ScriptStructRecord;
} // namespace detail

namespace sparks {
class BytecodeModule;
enum class VmReloadExecutions : uint8;
} // namespace sparks

class StringBuilderBase;
struct ScriptReloadReport;

// 공유 객체 하나에 둘 수 있는 runtime 수다(편집 World·Tryout World·미리보기 World — 고정 표라
// runtime 생성이 할당하지 않는다).
inline constexpr uint32 MaxScriptTypeShareRuntimes = 64;

// runtime 자리 번호가 없음을 나타낸다.
inline constexpr uint16 NoScriptTypeShareSlot = 0xffff;

// 공유 클래스 번호가 없음을 나타낸다.
inline constexpr uint32 NoScriptSharedClass = NumericLimits<uint32>::Max();

// TypeRegistry 하나에 등록한 Sparks 클래스를 그 위의 runtime 여럿이 함께 쓰게 한다(g2-D1).
//
// 목적: 편집 World·Tryout World처럼 TypeRegistry를 공유하는 World마다 runtime(VM session)이
// 따로 있을 때, 등록한 클래스의 함수표(attach·필드·이벤트)가 객체의 Registry를 묶은 runtime을
// 찾게 한다(g2-D3 dispatch).
//
// 쓰는 법: TypeRegistry 단위 스크립트 문맥을 쥐는 바깥 층이 하나 만들고, 그 TypeRegistry 위에
// 만드는 `ScriptRuntime`(또는 `ScriptSession`)에 넘긴다.
//
//   ScriptTypeShare share(allocator, types);
//   ScriptSession editor(allocator, &share);
//   ScriptSession tryout(allocator, &share);
//
// 수명: 넘긴 모든 runtime보다 오래 살아야 한다. 소멸 때 runtime이나 공유 클래스가 남았으면
// Fatal이다(함수표가 해제된 기록을 가리키게 된다). 생성 스레드 전용이다(TypeRegistry 등록과 같다).
class ROCKS_SCRIPTRUNTIME_API ScriptTypeShare final {
public:
    ScriptTypeShare(Allocator& allocator, TypeRegistry& types) noexcept;
    ~ScriptTypeShare() noexcept;

    ScriptTypeShare(const ScriptTypeShare&) = delete;
    ScriptTypeShare& operator=(const ScriptTypeShare&) = delete;

    // 공유하는 TypeRegistry다.
    TypeRegistry& Types() const noexcept {
        return *types_;
    }

    // 자리에 든 runtime 수다.
    uint32 RuntimeCount() const noexcept {
        return runtimes_;
    }

    // 등록되어 있는 공유 클래스 수다.
    usize ClassCount() const noexcept {
        return liveClasses_;
    }

    // 공유 모듈 항목 수다(경로 있는 모듈 — 넣은 runtime이 하나라도 있는 것).
    usize ModuleCount() const noexcept {
        return modules_.Size();
    }

    // 경로 path의 모듈을 넣은 runtime 수다(없으면 0).
    uint32 ModuleProviders(StringView path) const noexcept;

    // registry에 묶인 runtime이다(없으면 null — registry가 null이어도 null).
    ScriptRuntime* RuntimeFor(const ObjectRegistry* registry) const noexcept;

    // handle domain(ObjectRegistry::HandleDomain)의 Registry에 묶인 runtime이다(없으면 null).
    ScriptRuntime* RuntimeForDomain(uint64 domain) const noexcept;

    // 공유 객체의 모든 runtime을 새 프로그램 program(모듈 전체 — runtime마다 자기 경로의 모듈을
    // 고른다)으로 한 요청에 reload한다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.22절 b5-D1 —
    // 함께 쓰는 모듈의 R2는 그 모든 runtime의 객체를 한꺼번에 옮겨야 한다). 모듈을 넣은 첫
    // runtime(자리 순)이 TypeRegistry를 바꾸고, 모든 runtime의 VM 적용이 임시 반영에 성공해야
    // 확정한다 — 하나라도 실패면 모든 runtime이 이전 revision 그대로다. 보고는 runtime 합계다.
    // 모든 runtime의 실행 밖에서 부른다(ScriptRuntime::ReloadModules와 같다).
    //   StringBuilder<256> reason(allocator);
    //   auto report = share.ReloadModules(program, sparks::VmReloadExecutions::Cancel, reason);
    // 실패(reason에 영어 한 줄): 어느 runtime이 실행 중이면 WrongContext, runtime의 경로가
    // program에 없거나 program 모듈을 넣은 runtime이 없으면(모듈 목록 변경 — EI6b6)
    // InvalidArgument, 그 밖은 ScriptRuntime::ReloadModules의 오류다.
    Result<ScriptReloadReport> ReloadModules(Span<const sparks::BytecodeModule* const> program,
                                             sparks::VmReloadExecutions executions,
                                             StringBuilderBase& reason) noexcept;

private:
    friend class ScriptRuntime;
    friend struct detail::ScriptClassOps;
    friend struct detail::ScriptEventOps;

    struct Slot {
        ScriptRuntime* runtime = nullptr;
        const ObjectRegistry* registry = nullptr;
        uint64 domain = 0;
    };

    // runtime을 빈 자리에 넣는다. 자리가 없으면 Fatal이다(원인 로그).
    uint16 Enter(ScriptRuntime& runtime) noexcept;
    // 자리를 비운다(묶인 Registry도 지운다).
    void Leave(uint16 slot) noexcept;
    // 자리의 묶인 Registry를 바꾼다(null이면 묶이지 않음).
    void Bind(uint16 slot, const ObjectRegistry* registry) noexcept;
    ScriptRuntime* RuntimeAt(uint16 slot) const noexcept {
        return slot < MaxScriptTypeShareRuntimes ? slots_[slot].runtime : nullptr;
    }

    // 공유 클래스 번호를 잡는다(빈 번호를 다시 쓴다). 실패는 할당 실패다.
    Result<uint32> AddClass(TypeId type) noexcept;
    // 공유 클래스 번호를 놓는다.
    void RemoveClass(uint32 shared) noexcept;
    // type의 공유 클래스 번호다(없으면 NoScriptSharedClass).
    uint32 FindClass(TypeId type) const noexcept;

    // 경로 path의 모듈 항목이다(없으면 null).
    detail::ScriptSharedModule* FindModule(StringView path) const noexcept;
    // 모듈(경로가 있어야 한다)의 항목을 만든다(제공 수 0). 실패는 할당 실패다.
    Result<detail::ScriptSharedModule*> AddModule(StringView path,
                                                  const sparks::BytecodeModule& bytecode) noexcept;
    // 모듈 항목을 지운다(공유 객체가 쥔 등록 기록이 비어 있어야 한다).
    void RemoveModule(detail::ScriptSharedModule* module) noexcept;
    // 떠나는 runtime의 옛 revision 기록 중 아직 회수되지 않은 revision의 것을 넘겨받는다(28장
    // 32.44절 c4c-D5 — 다른 World의 객체가 그 revision을 쥐는 동안 함수표 문맥·필드 연산표로 산다).
    // 할당 실패는 Fatal이다(원인 로그 — 놓으면 남은 객체의 함수표가 해제된 기록을 가리킨다).
    void KeepRetired(ScriptRuntime& runtime) noexcept;
    // 넘겨받은 기록 중 revision이 회수된 것을 놓는다.
    void ReleaseKept() noexcept;

    // 넘겨받은 옛 revision 기록 하나다(셋 중 하나만 채운다).
    struct KeptRecord {
        UniquePtr<detail::ScriptClassRecord> classRecord;
        UniquePtr<detail::ScriptEnumRecord> enumRecord;
        UniquePtr<detail::ScriptStructRecord> structRecord;
        TypeId id{};
        uint32 revision = 0;
    };

    Allocator* allocator_;
    TypeRegistry* types_;
    Slot slots_[MaxScriptTypeShareRuntimes] = {};
    uint32 runtimes_ = 0;
    // 공유 클래스 번호마다 TypeId다(빈 번호는 TypeId{}).
    Array<TypeId> classes_;
    usize liveClasses_ = 0;
    Array<UniquePtr<detail::ScriptSharedModule>> modules_;
    Array<KeptRecord> kept_;
};

} // namespace rocks
