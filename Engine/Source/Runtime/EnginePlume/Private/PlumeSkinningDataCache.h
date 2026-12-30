#pragma once

#include "PlumeSkinningData.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 포트 인스턴스 하나의 등록
// 요청이다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 사용자 등록).
// lod가 −1이면 LOD를 쓰지 않는다(정점 창이 없거나 모드가 None — 뼈 값만 읽는다). preSkin이면
// vertices(인스턴스 정점 창)와 lease(인스턴스 lease)를 복제해 PreSkin 정점 소스로 연다(같은 메시
// 객체라 같은 창이다).
struct PlumeSkinningRequest {
    int32 lod = -1;
    bool preSkin = false;
    AssetManager* manager = nullptr;
    const AssetLease* lease = nullptr;
    const SkinnedMeshLodVertices* vertices = nullptr;
};

// 인스턴스가 올린 사용자 셈의 기록이다(UE FSkeletalMeshSkinningDataUsage — 해제는 이것만 내린다).
struct PlumeSkinningUsage {
    int32 lod = -1;
    bool matrix = false;
    bool preSkin = false;
};

// World의 공유 skinning 항목 목록이다(UE FNDI_SkeletalMesh_GeneratedData — 9.21.5절).
// PlumeWorldSubsystem이 하나를 갖는다. (컴포넌트, 컴포넌트 로드 사본)마다 항목 하나를 만들고, 같은
// 컴포넌트·사본을 읽는 포트 인스턴스가 SharedPtr로 같이 쥔다. 캐시는 약한 목록만 갖는다 — 마지막
// SharedPtr이 놓이면 항목이 사라진다.
//
// 사용 예(포트 초기화):
//   auto data = cache.Acquire(component, copy);
//   PlumeSkinningUsage usage;
//   auto registered = cache.Register(world, *data.Value(), request, usage);
//   // 거짓이면 pose를 읽지 못함 — 항목을 놓고 None으로 결합한다.
//
// 스레드: 모두 게임 스레드(World 소유 스레드)다. VM worker는 같은 phase 안에서 항목 값을 읽기만
// 한다(9.21.5절 동시성 불변식).
class ROCKS_ENGINEPLUME_API PlumeSkinningDataCache {
public:
    explicit PlumeSkinningDataCache(Allocator& allocator) noexcept;

    // component·copy의 항목이다(없으면 만든다 — 값은 아직 비었다, valid 거짓). 오류: 할당 실패.
    Result<SharedPtr<PlumeSkinningData>>
    Acquire(ObjectHandle component, const SharedPtr<const SkinnedMeshShared>& copy) noexcept;

    // 사용자 등록이다(9.21.5절 등록 1–3). 항목 값이 비었으면 컴포넌트 pose로 채운다. 참이면
    // 등록했고 usage에 올린 셈을 적는다. 거짓이면 pose를 읽지 못했다(사본 다름·generation 다름·뼈
    // 길이 어긋남 — 셈은 그대로, 호출자는 항목을 쓰지 않는다). 오류: 행렬·PreSkin 배열 할당,
    // PreSkin lease 복제 실패(셈은 그대로).
    Result<bool> Register(World& world, PlumeSkinningData& data,
                          const PlumeSkinningRequest& request, PlumeSkinningUsage& usage) noexcept;

    // usage의 셈만 내린다(9.21.5절 해제). LOD 사용자가 0이 되면 그 값을 놓는다. usage는 빈 값이
    // 된다.
    static void Unregister(PlumeSkinningData& data, PlumeSkinningUsage& usage) noexcept;

    // 항목 하나를 이 프레임에 tick한다(9.21.5절 tick — 프레임에 한 번, 건너뛰어도 tickedFrame =
    // frame).
    static void TickEntry(World& world, PlumeSkinningData& data, uint64 frame) noexcept;

    // phase tick 맨 앞이다(9.21.5절 tick 차례): 끝난 약한 참조를 지우고, 이 프레임 아직 tick하지
    // 않았고 항목 tick phase ≤ phase인 항목을 tick한다. 마지막 phase(PreRender)는 남은 항목을 모두
    // tick한다.
    void TickEntriesInPhase(World& world, uint32 phase, uint64 frame) noexcept;

    // 컴포넌트 선행 다음 Plume phase다(9.21.5절 tick 차례 — tick 설정 phase, lateTick이면
    // LateUpdate와 max, physics 섞기면 Physics와 max). 컴포넌트를 읽지 못하면 PreRender다.
    static uint32 EntryPhase(World& world, ObjectHandle component) noexcept;

    // 약한 목록을 비운다(World 정리 — 인스턴스를 지운 뒤).
    void Clear() noexcept;

    // 살아 있는 항목 수다(시험·진단).
    usize LiveCount() const noexcept;

private:
    Allocator* allocator_;
    Array<WeakPtr<PlumeSkinningData>> entries_;
};

} // namespace rocks
