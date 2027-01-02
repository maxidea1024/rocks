#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeChannel.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 스크립트가 효과 채널 원소를 읽는 포트다(UE UNiagaraDataInterfaceDataChannelRead
// "DataChannelRead" — Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.6절). 멤버 핀은 "DataChannel interface"(UE 철자)이고 함수는 Num·Read·Consume(판 0,
// CPU)이다.
// Read·Consume은 채널 변수 이름의 가변 출력 핀을 낸다. 원소로 입자를 만드는
// 함수(SpawnConditional·SpawnDirect· ScaleSpawnCount·GetNDCSpawnData)는 12.15.7절이 더한다.
//
// 읽는 묶음은 readCurrentFrame이면 이번 프레임, 아니면 이전 프레임이다(이전 프레임을 두지 않는
// 채널은 0개 — 포트마다 한 번 Warning).
//
// 사용 예(채널 원소마다 한 입자의 자리를 읽는다):
//   port.channel = impactsChannel;
//   // 그래프: Read(DataChannelRead = port, Index = Particles.UniqueID) → Position
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(DisplayName = "Data Channel Reader")
class ROCKS_ENGINEPLUME_API ChannelReadPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit ChannelReadPort(Allocator& allocator) noexcept;

    // 모든 칸이 같은가(UE Equals).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 모든 칸을 복사한다(UE CopyToInternal). 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 칸 사본을 가진 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
    // 채널이 비지 않았으면 그것을 낸다(시스템 쿠킹이 Hard 의존으로 적는다).
    Result<void> CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Data Channel",
                   Help = "The data channel to access and read from.")
    SoftObjectRef<PlumeChannel> channel;

    ROCKS_PROPERTY(Edit, Category = "Parameters", EnableIf = "!autoLinkToSpawningChannel",
                   Help = "Access Context used when accessing data channel data. Controls which of "
                          "the data channel's internal data it will return for this port to read. "
                          "Can be empty for systems using autoLinkToSpawningChannel.")
    PlumeChannelAccessContext accessContext;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Data Channel",
                   Help = "If true this port will attempt to automatically link itself to the "
                          "data channel it's being spawned by.")
    bool autoLinkToSpawningChannel = true;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Data Channel",
                   Help = "If this port should read the current frame's data from the Data "
                          "Channel. If false, the port will read from the previous frame if it's "
                          "available. Reading the current frame allows us to use the most current "
                          "data and have the least possible latency from the source. However, it "
                          "introduces a tick order dependency between this read and the "
                          "Blueprints, Game Code or other Plume Systems writing into this Data "
                          "Channel. If this port reads data before those writing to the Data "
                          "Channel have executed, then that data will be missed. Reading the "
                          "previous frame allows us to avoid this tick order dependency. We can be "
                          "sure we are reading all data that is written to the Data Channel, "
                          "regardless of when the writes happened in the frame. However it does "
                          "introduce a 1 frame delay in the data being read and so can cause "
                          "latency/lag.")
    bool readCurrentFrame = false;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Data Channel",
                   Help = "The source Data Channel data for this port will be refreshed every "
                          "frame. Some Data Channels have multiple separate data elements for "
                          "things such as spatial subdivision. Each port will request the correct "
                          "one for it's owning system instance from the data channel. Depending on "
                          "the Data Channel this could be an expensive search so we should avoid "
                          "doing this every tick if possible. However it may be required. For "
                          "example if the Plume System is moving and reading from a spatially "
                          "sub-divided data channel such as the Islands type.")
    bool updateSourceDataEveryTick = true;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Spawning",
                   Help = "When true, Emitter.Spawn group for any spawned particles will be "
                          "overridden to the index of the data channel element that generated "
                          "that spawn. Doing this will submit all data channel spawns individually "
                          "and will be less performant. However it will allow particles to access "
                          "the data channel data that generated then via the SpawnGroup value.")
    bool overrideSpawnGroupToChannelIndex = false;

    ROCKS_PROPERTY(Edit, Advanced, Category = "Data Channel",
                   Help = "If a system is ticking multiple times in a single frame (for example "
                          "due to fixed tick delta time or because the user is scrubbing the "
                          "desired time in the timeline), it is usually not desirable to also "
                          "spawn new particles every tick for the data channel entries, as the "
                          "data channel itself doesn't change. When enabled, the emitter will only "
                          "spawn particles on the last subtick of the frame.")
    bool onlySpawnOnceOnSubticks = true;
};

} // namespace rocks
