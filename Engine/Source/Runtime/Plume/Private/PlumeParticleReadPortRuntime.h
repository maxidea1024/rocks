#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeEmitterBindingMode.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// ParticleRead 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/09.16-Pu8f5ParticleRead.ko.md
// 9.16.4절). 결합 설정(mode·이름 사본)을 가지고, 인스턴스 데이터(PlumeParticleReadInstance)에
// (함수, 속성 값)마다 푼 결합 항목을 둔다. 함수 26개는 모두 읽기만 하므로 worker가 동시에 불러도
// 된다(RequiresSerial 없음). allocator는 인스턴스 데이터(항목 배열·속성 값 사본)를 잡는 데 쓰고 이
// 객체보다 오래 산다(MakeRuntime은 모듈 allocator — 시험이 실패 allocator를 넣는다).
class ROCKS_PLUME_API PlumeParticleReadPortRuntime final : public PlumePortRuntime {
public:
    PlumeParticleReadPortRuntime(Allocator& allocator, PlumeEmitterBindingMode mode,
                                 String emitterName) noexcept;

    // 결합을 풀고 이 근원의 외부 함수 선언마다 결합 항목을 만든다. 결합·속성 문제는 Warning과 함께
    // 성공한다(함수는 기본값). 오류: 할당 실패(만든 항목을 모두 놓고 돌아간다).
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    // 결합 항목 배열을 놓는다.
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;

    // 함수 26개(판 1, 9.16.2절 성분 수·specifier)를 그 결합 항목에 결합한다. 그 밖은 NotFound다.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

private:
    Allocator* allocator_;
    PlumeEmitterBindingMode mode_;
    String emitterName_;
};

} // namespace rocks
