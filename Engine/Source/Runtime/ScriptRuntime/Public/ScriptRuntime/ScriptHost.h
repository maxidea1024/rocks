#pragma once

#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ObjectRegistry;

// Sparks VM의 엔진 host다(Docs/Design/ScriptRuntime.ko.md — EI2). ObjectRegistry 하나에 묶이고 그
// Registry보다 먼저 소멸한다(SR-D2 — VM의 Ref 값은 이 Registry 안의 handle이다). 모든 함수는
// Registry 소유 스레드에서만 부른다(SR-D11).
//
// handle 표현(SR-D2): VM Ref 값(u64) = 상위 32비트 slot, 하위 32비트 generation. 0은 null이다.
// 생존(IsAlive): Alive와 DestroyRequested는 살아 있다(파괴 요청 대상은 같은 프레임에 null이 아니다
// — SparksBinding B12, 비 const 호출·setter 건너뛰기는 호출이 생명 주기로 정한다).
//
// 지금(EI2b) 하는 것: handle 변환, IsAlive, GetContext. 엔진 묶기·호출(Bind·GetField·SetField·
// CallNative·IsA)은 EI2c, 로드·유지 자원은 EI4 — 그 전에는 묶기가 거부되고(사유를 남긴다) 호출은
// ContractViolation이다.
class ROCKS_SCRIPTRUNTIME_API ScriptHost final : public sparks::VmHost {
public:
    // registry·access는 이 host보다 오래 산다.
    ScriptHost(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept;

    ScriptHost(const ScriptHost&) = delete;
    ScriptHost& operator=(const ScriptHost&) = delete;

    ObjectRegistry& Registry() const noexcept {
        return *registry_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 엔진 handle을 VM Ref 값으로 바꾼다. null은 0이다. 이 Registry의 handle이 아니면
    // WrongContext다 (VM에 다른 Registry의 handle을 넘기지 않는다).
    Result<uint64> ToVm(ObjectHandle handle) const noexcept;

    // VM Ref 값을 이 Registry의 handle로 되살린다(0은 null handle). 검증 전 값이다 — 쓰는 쪽은 늘
    // Registry의 생존·문맥 검사를 거친다(살아 있는지는 IsAlive가 본다).
    ObjectHandle FromVm(uint64 value) const noexcept;

    // GetContext가 돌려줄 문맥 객체다(EI3가 ScriptableComponent를 준다). null이면 문맥이 없다
    // (GetContext가 ContractViolation). 이 Registry의 handle이어야 한다(아니면 WrongContext).
    Result<void> SetContext(ObjectHandle context) noexcept;

    // ---- VmHost ----
    Result<sparks::VmHostBinding> Bind(const sparks::VmBindRequest& request,
                                       StringBuilderBase& reason) noexcept override;
    bool IsAlive(uint64 handle) noexcept override;
    void ReleaseHeld(uint64 handle) noexcept override;
    uint64 StartLoad(uint64 assetLo, uint64 assetHi) noexcept override;
    LoadState WatchLoad(uint64 request, bool take, uint64& value, uint64& error) noexcept override;
    sparks::VmFaultKind GetContext(sparks::VmHostCall& call) noexcept override;
    sparks::VmFaultKind GetField(sparks::VmHostCall& call, uint64 object) noexcept override;
    sparks::VmFaultKind SetField(sparks::VmHostCall& call, uint64 object) noexcept override;
    sparks::VmFaultKind CallNative(sparks::VmHostCall& call) noexcept override;
    sparks::VmFaultKind MakeLiteral(sparks::VmHostCall& call) noexcept override;

private:
    ObjectRegistry* registry_;
    ObjectAccessContext access_;
    ObjectHandle context_{};
};

} // namespace rocks
