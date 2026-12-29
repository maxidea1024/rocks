#pragma once

#include "SkeletalMeshPortSettings.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

class World;
struct SkeletalMeshPortFound;
struct SkeletalMeshPortInstanceData;

// SkeletalMeshPort 실행 객체다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md
// 9.21.4·9.21.5절). 칸 사본(SkeletalMeshPortSettings)을 가지고, 인스턴스
// 데이터(SkeletalMeshPortInstanceData)에 찾은 메시의 lease·LOD 정점 창·영역·뼈 목록·필터·공유
// skinning·변환을 둔다. 앞 tick이 다시 만들기를 판단하고 변환을 다시 읽으며 공유 skinning tick을
// 부탁한다. 읽기 함수는 worker가 동시에 불러도 된다. allocator는 인스턴스 데이터의 배열을 잡는 데
// 쓰고 이 객체보다 오래 산다(MakeRuntime은 모듈 allocator).
class ROCKS_ENGINEPLUME_API SkeletalMeshPortRuntime final : public PlumePortRuntime {
public:
    SkeletalMeshPortRuntime(Allocator& allocator, SkeletalMeshPortSettings settings) noexcept;

    // 찾기·lease·메시 검사·변환·bounds·공유 skinning·영역·필터를 채운다(9.21.5절 초기화). 메시가
    // 없어도 성공한다(함수는 기본값). 오류: 영역 고르기 실패(InvalidArgument — Warning 뒤),
    // skinning 크기 잡기 실패, 할당 실패.
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 다시 만들기 판단, 변환 갱신, 공유 skinning tick 부탁이다(9.21.5절 tick). 참이면 다시 만들기
    // 요청이다.
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // 판 11 뼈·소켓·bounds 함수를 결합한다(삼각형·정점 함수는 PU8g4c — 지금은 NotFound).
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;
    // 컴포넌트가 있고 requireCurrentFrameData면 컴포넌트 선행 다음 phase부터다(9.21.5절 tick 차례).
    PlumePortTickGroups TickGroups(const void* data) const noexcept override;

    const SkeletalMeshPortSettings& Settings() const noexcept {
        return settings_;
    }

private:
    // 찾은 메시를 붙잡고 검사해 칸을 채운다(9.21.4절 상주·LOD·메시 검사, 9.21.5절 초기화 3–8).
    // 오류는 초기화 실패다.
    Result<void> OpenMesh(SkeletalMeshPortInstanceData& state,
                          const PlumePortInstanceContext& context, World* world) const noexcept;
    // 상주하지 않은 메시의 로드를 요청한다(9.20.4절 "상주하지 않음"과 같다).
    void RequestLoad(SkeletalMeshPortInstanceData& state) const noexcept;
    // 공유 skinning 항목을 얻고 사용자로 등록한다(9.21.5절 초기화 4). 오류는 초기화 실패다.
    Result<void> AcquireSkinning(SkeletalMeshPortInstanceData& state,
                                 const PlumePortInstanceContext& context,
                                 World& world) const noexcept;
    // 등록을 내리고 항목을 놓는다.
    static void ReleaseSkinning(SkeletalMeshPortInstanceData& state) noexcept;

    Allocator* allocator_;
    SkeletalMeshPortSettings settings_;
};

} // namespace rocks
