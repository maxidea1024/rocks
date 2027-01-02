#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Hlod/HlodStats.h>
#include <World/World.h>

namespace rocks {

namespace detail {
class HlodWorld;
} // namespace detail

// 내려간 셀을 먼 모습(HlodActor)으로 바꿔 보이고, 셀이 올라오면 숨긴다(UE
// UWorldPartitionHLODRuntimeSubsystem — Docs/Design/Hlod 6장). 바꿀 때 빈 곳이 보이지 않게,
// 이어받을 쪽이 그릴 준비를 마칠 때까지 앞의 것을 남겨 둔다.
//
// Hlod 모듈이 게임·Tryout World에 저절로 만든다. 월드 스트리밍이나 렌더 장면이 없는 World와 전용
// 서버에서는 아무 일도 하지 않고, HLOD 셀도 읽지 않는다. 동작은 CVar hlod.*로 바꾼다.
//
// 사용 예(남겨 둔 셀이 많은지 본다):
//   if (const auto* hlod = world.GetSubsystem<HlodSubsystem>(); hlod != nullptr) {
//       const HlodStats stats = hlod->Stats();
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_HLOD_API HlodSubsystem final : public WorldSubsystem {
public:
    explicit HlodSubsystem(Allocator& allocator) noexcept;
    ~HlodSubsystem() override;

    HlodSubsystem(const HlodSubsystem&) = delete;
    HlodSubsystem& operator=(const HlodSubsystem&) = delete;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Hlod", 게임·Tryout World 전용).
    static WorldSubsystemType Type() noexcept;

    // 월드 스트리밍에 자기를 단다. 오류: 다른 IStreamingCellHold가 이미 있으면 AlreadyExists, 할당
    // 실패.
    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    // 전환을 기다리는 시간을 재는 시계(ns, 단조)다. null이면 platform::MonotonicNanoseconds다.
    // context는 다시 바꾸거나 World가 끝날 때까지 산다.
    void SetClock(uint64 (*clock)(void* context) noexcept, void* context) noexcept;

    HlodStats Stats() const noexcept;

private:
    Allocator* allocator_;
    // 할 일이 없는 World면 비어 있다.
    UniquePtr<detail::HlodWorld> state_;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::HlodSubsystem, ROCKS_HLOD_API)
