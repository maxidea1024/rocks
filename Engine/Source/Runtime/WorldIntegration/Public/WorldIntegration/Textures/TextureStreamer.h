#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Task/WorkerScheduler.h>
#include <TextureStreaming/DeviceMemoryBudget.h>
#include <TextureStreaming/ResidencyPlanner.h>
#include <TextureStreaming/TextureGroupLimits.h>
#include <WorldIntegration/Textures/TextureStreamerTypes.h>
#include <WorldIntegration/Textures/TextureUseRecorder.h>

namespace rocks::graphics {
class Device;
} // namespace rocks::graphics

namespace rocks::render {
class RenderLane;
struct TextureStreamingSettings;
} // namespace rocks::render

namespace rocks {

// 텍스처의 상주 mip을 프레임마다 맞춘다(Docs/Design/TextureStreaming 5.7.2절). 상주 계획
// (ResidencyPlanner)과 전송 큐(MipTransferQueue)를 하나씩 갖고, 장면의 사용 기록을 계획에 넣고,
// 계획이 정한 전송을 시작한다. 전송이 끝나도 렌더 handle은 그대로이고 가리키는 장치 텍스처만
// 바뀐다.
//
// 사용 예(게임 lane):
//
//   TextureStreamer streamer(allocator, &scheduler, lane, device, provider);
//   auto id = streamer.Add({.asset = asset, .handle = handle, .fullDesc = full, .plan = plan,
//                           .residentMips = tail});
//   auto user = streamer.AddUser(world, {.bounds = worldBounds}, uses);  // 컴포넌트 하나
//   // 프레임마다:
//   streamer.Tick({.viewpoints = viewpoints});
//   for (const StreamedTextureChange& change : streamer.Changes()) { ... }
//   // 물체가 움직이면: streamer.MoveUser(user.Value(), {.bounds = newBounds});
//   // 텍스처를 놓을 때(handle을 Retire하기 전): streamer.Remove(id.Value());
//   // 끝낼 때(렌더 lane의 종료보다 먼저): streamer.Shutdown();
//
// 등록과 사용 기록은 따로다. 기록은 AssetId를 가리키므로 텍스처를 등록하기 전에 넣어도 되고,
// 등록을 지웠다 다시 해도 남는다.
//
// 화면에 보이는지는 상주 계획이 사용자의 자리와 관찰 지점의 절두체로 판단한다(5.8.2절).
//
// 등록마다 목표를 정하는 방법이 하나다:
// - 계획: 사용 기록과 관찰 지점, 예산으로 정한다.
// - 고정: SetFixedMips로 준 mip 수까지 올리고 내리지 않는다. 스트리밍을 끄면(SetEnabled) 모든
//   등록의 고정 목표가 읽을 수 있는 mip 전부다.
//
// 결정성: 계산은 시작한 뒤 framesPerUpdate번째 Tick에서 거둔다. 사용 기록이 10만 개를 넘으면 10만
// 개마다 한 Tick 늦다. worker의 빠르기와 수, 등록한 순서는 결과를 바꾸지 않는다. 전송이 끝나는
// 프레임은 IO와 장치에 달려 있다. 풀을 장치 메모리에 맞추면(TextureStreamingSettings::vramPercent)
// 예산도 장치가 지금 쓰는 양에 달려 있다. 같은 결과가 필요한 시험은 vramPercent를 0으로 둔다.
//
// 스레드: 모든 함수는 게임 lane(RenderLane을 시작한 스레드)에서 부른다.
// 수명: scheduler, lane, device, provider, allocator는 streamer보다 오래 산다. 계산은 worker에서
// 메모리를 잡으므로 allocator는 여러 스레드의 할당과 해제를 지원해야 한다(SystemAllocator는
// 지원한다). 파괴하기 전에 Shutdown을 부른다(파괴자도 부른다).
class ROCKS_WORLDINTEGRATION_API TextureStreamer final : public TextureUseRecorder {
public:
    // scheduler가 null이면 계산을 거두는 Tick에서 바로 한다.
    TextureStreamer(Allocator& allocator, WorkerScheduler* scheduler, render::RenderLane& lane,
                    graphics::Device& device, TextureMipProvider& provider) noexcept;
    ~TextureStreamer() noexcept;

    TextureStreamer(const TextureStreamer&) = delete;
    TextureStreamer& operator=(const TextureStreamer&) = delete;

    // ---- 설정 ----

    // CVar에서 읽은 설정을 모두 적용한다(Docs/Design/TextureStreaming 5.7.5절). 호스트가 프레임마다
    // 부른다. 앞에서 준 값과 같으면 아무 일도 하지 않는다.
    //
    //   textures.Streamer().ApplySettings(render::TextureStreamingSettingsFromCVars());
    //
    // 아래의 Set 함수를 한 번에 부르는 것과 같다. 오류: 값의
    // 범위가 틀리면 InvalidArgument이고 아무것도 바꾸지 않는다. 처음 한 번은 로그에도 적는다.
    Result<void> ApplySettings(const render::TextureStreamingSettings& settings) noexcept;

    // 다음 계산부터 쓸 설정이다. framesPerUpdate는 계산을 시작해서 거둘 때까지의 Tick 수다(기록
    // 10만 개마다 하나씩 더한다). 오류:
    // 값의 범위가 틀리면 InvalidArgument(ResidencyPlanner::SetSettings와 같다. 설정은 그대로다).
    // 지금과 같은 값이면 아무 일도 하지 않는다.
    Result<void> SetSettings(const streaming::ResidencySettings& settings) noexcept;
    const streaming::ResidencySettings& Settings() const noexcept {
        return settings_;
    }

    // 거짓이면 모든 등록을 전체 상주로 올린다. 처음 값은 거짓이다. 실행 중에 바꿀 수 있다.
    void SetEnabled(bool enabled) noexcept;
    bool IsEnabled() const noexcept {
        return enabled_;
    }
    // 모든 등록에서 빼는 위쪽 mip의 수다. 처음 값은 0이다. 지형 맵과 HierarchicalLOD 그룹, 고정
    // 목표인 등록에서는 빼지 않는다.
    void SetMipBias(uint32 mipBias) noexcept;
    // 그룹의 최대 크기를 고르는 등급이다(Docs/Design/TextureStreaming 5.10.2절). 처음 값은 아무것도
    // 줄이지 않는다. 고정 목표인 등록에도 듣는다. 상한이 내려가면 계획이 정하는 등록은 내리고,
    // 고정 목표인 등록은 이미 올린 mip을 그대로 둔다. 오류: 범위 밖이면 InvalidArgument이고
    // 그대로다.
    Result<void> SetGroupLevels(const streaming::TextureGroupLevels& levels) noexcept;
    const streaming::TextureGroupLevels& GroupLevels() const noexcept {
        return groupLevels_;
    }
    // 관찰 지점의 배율에 곱하는 값이다. 처음 값은 1이다. 오류: 0보다 크고 100 이하가 아니면
    // InvalidArgument.
    Result<void> SetBoost(float boost) noexcept;

    // 한 Tick에 렌더 lane으로 넘기는 올림의 상한이다(Docs/Design/TextureStreaming 5.10.3절).
    // 처음에는 없다. 고정 목표의 올림도 센다.
    void SetUploadLimits(const streaming::MipTransferLimits& limits) noexcept {
        transfers_.SetLimits(limits);
    }

    // SetEnabled가 값을 바꾼 횟수다. 적어 둔 값과 다르면 그 사이에 켜져 있던 때가 있다.
    uint32 EnabledChanges() const noexcept {
        return enabledChanges_;
    }

    // ---- 텍스처 ----

    // 텍스처를 등록한다. 오류: asset이나 handle이 null, mip 수가 앞뒤가 맞지 않음, plan이 틀림,
    // 꼬리보다 큰 mip 가운데 BC 블록의 배수가 아닌 것이 있음 InvalidArgument, primary인데 같은
    // asset의 primary 등록이 이미 있음 AlreadyExists, Shutdown 뒤 ShuttingDown, 할당 실패
    // OutOfMemory.
    Result<StreamedTextureId> Add(const StreamedTextureDesc& desc) noexcept;

    // 등록을 지운다. 진행 중인 전송은 취소하고 결과는 버린다. 부른 뒤 바로 handle을 Retire해도
    // 된다. 사용 기록은 남는다. 죽은 id는 무시한다. 같은 handle을 다시 등록하려면 렌더 lane을 비운
    // 뒤 장치 텍스처의 mip 수를 새로 읽어야 한다: 이미 lane에서 돌던 전송은 끝까지 간다.
    void Remove(StreamedTextureId texture) noexcept;

    // asset의 사용 기록을 이 등록으로 옮긴다. 전의 primary 등록은 기록이 없는 등록이 된다. 죽은
    // id는 무시한다. 전의 등록을 지우려면 이것을 먼저 부른다: 새 등록은 자기 계산이 끝날 때까지 전
    // 등록의 결정으로 "다 올라왔다"를 판단한다(전체 mip 수가 같을 때). 먼저 지우면 이어받을 결정이
    // 없다.
    //
    //   streamer.MakePrimary(next);
    //   streamer.Remove(previous);
    void MakePrimary(StreamedTextureId texture) noexcept;

    // 고정 목표를 정한다. 0이면 계획으로 돌아간다. 읽을 수 있는 mip 수보다 크면 그 수로 본다. 이미
    // 더 많이 상주하면 내리지 않는다. 전에 실패해 멈춘 등록은 다시 시도한다. 죽은 id는 무시한다.
    void SetFixedMips(StreamedTextureId texture, uint32 mips) noexcept;

    // 지금 상주하는 mip 수다. 죽은 id는 0이다.
    uint32 ResidentMips(StreamedTextureId texture) const noexcept;
    // 지금 상주하고 진행 중인 전송이 끝난 뒤에도 남을 mip 수다. 내리는 중이면 그 목표이고, 아니면
    // ResidentMips와 같다. "모두 올라왔다"를 이것으로 판단하면 곧 내려갈 mip을 세지 않는다. 죽은
    // id는 0이다.
    uint32 KeptMips(StreamedTextureId texture) const noexcept;
    // 지금 읽을 수 있는 mip이 모두 있고, 진행 중인 전송이 끝나도 그대로인지다. 설치되지 않은 선택
    // mip과, 고정 목표로 올리다 읽지 못한 선택 mip은 세지 않는다. 계획이 올리다 읽지 못한 것은
    // 모자란 것으로 본다. 고정 목표가 생기면 그 mip을 다시 읽어 보기 때문이다. 죽은 id는 거짓이다.
    bool HasAllMips(StreamedTextureId texture) const noexcept;
    // 선택 mip을 뺀 mip 수다. 그룹의 상한이 더 작으면 그 수다. 죽은 id는 0이다.
    uint32 RequiredMips(StreamedTextureId texture) const noexcept;
    // 고정 목표에 닿았는지, 닿지 못하고 멈췄는지다. 고정 목표가 없거나 죽은 id면 둘 다 거짓이다.
    bool HasReachedFixedMips(StreamedTextureId texture) const noexcept;
    bool HasFixedFailed(StreamedTextureId texture) const noexcept;

    // 실패한 전송과 배운 장치 메모리의 상한을 모두 잊고 다시 시도하게 한다(장치를 다시 만든 뒤).
    void ClearFailures() noexcept;

    // ---- pin(Docs/Design/TextureStreaming 5.10.4절) ----

    // 화면에 아직 보이지 않는 텍스처의 mip을 미리 올리고 지킨다. 게임은 TextureRenderCache의 같은
    // 함수를 쓴다: 스트리밍하지 않는 텍스처는 여기에 없어 PinStatus가 늘 Waiting이다.
    //
    // 자리가 있는지는 상주 계산이 정한다. 계획이 정하는 등록만 예산을 쓴다. 고정 목표인 등록은 그
    // 목표까지의 요구를 바로 받아들이고, 그보다 큰 요구는 Rejected다.
    // 오류: texture가 null이거나 mips가 0 InvalidArgument, Shutdown 뒤 ShuttingDown, 할당 실패
    // OutOfMemory.
    Result<TexturePinId> Pin(const TexturePinDesc& desc) noexcept;
    // 죽은 id는 무시한다.
    void Unpin(TexturePinId pin) noexcept;
    // 마지막으로 거둔 계산이 정한 것과 지금 상주하는 mip으로 답한다. 계산을 기다리지 않는다.
    TexturePinStatus PinStatus(TexturePinId pin) const noexcept;
    // pin을 만들 때 준 값이다. 죽은 id면 null이다. 다음 Pin, Unpin, Tick까지 유효하다.
    const TexturePinDesc* FindPin(TexturePinId pin) const noexcept;

    // ---- 사용 기록(TextureUseRecorder) ----

    // 컴포넌트 하나를 더한다. 같은 텍스처가 여러 번 있으면 가장 큰 요구가 듣는다. 오류: place나
    // texelFactor가 틀리거나 texture가 null이면 InvalidArgument, Shutdown 뒤 ShuttingDown, 할당
    // 실패 OutOfMemory.
    Result<TextureUserId> AddUser(uint32 world, const TextureUserPlace& place,
                                  Span<const TextureUse> uses) noexcept override;
    // 쓰는 텍스처의 목록을 바꾼다. 실패하면 전의 목록이 남는다. 두 목록에 다 있는
    // 텍스처는 화면에 보인 때를 이어받는다. 오류는 AddUser와 같고, 죽은 id는 StaleHandle이다.
    Result<void> SetUses(TextureUserId user, Span<const TextureUse> uses) noexcept override;
    // 자리만 바꾼다. 오류: 틀린 place InvalidArgument, 죽은 id StaleHandle.
    Result<void> MoveUser(TextureUserId user, const TextureUserPlace& place) noexcept override;
    // 죽은 id는 무시한다.
    void RemoveUser(TextureUserId user) noexcept override;
    bool IsUserSettled(TextureUserId user, TextureUserId replaced) noexcept override;
    bool TakeSharperTextures(TextureUserId user) noexcept override;
    uint64 SharperRevision() const noexcept override {
        return sharperRevision_;
    }

    // 자리를 모르는 사용자(데칼, 후처리, UI 머티리얼 등)를 하나 더하고 뺀다. 하나라도 있으면 그
    // 텍스처는 늘 보이는 것으로 치고 모든 mip을 요구한다. 관찰 지점이 없어도 같다. 오류: null
    // InvalidArgument, Shutdown 뒤 ShuttingDown, 할당 실패 OutOfMemory.
    // 없는 것을 빼면 무시한다.
    Result<void> AddUnmeasuredUser(AssetId texture) noexcept override;
    void RemoveUnmeasuredUser(AssetId texture) noexcept override;
    // 지금 그런 사용자의 수다(진단과 시험).
    uint32 UnmeasuredUsersOf(AssetId texture) const noexcept;

    // ---- 진행 ----

    // 프레임마다 한 번 부른다. 끝난 전송을 받고, 거둘 때가 된 계산의 요청을 시작하고, 새 계산을
    // 낸다. Shutdown 뒤에는 아무것도 하지 않는다.
    void Tick(const TextureStreamerInput& input) noexcept;

    // 마지막 Tick에서 끝난 전송이다. 다음 Tick이나 Add까지 유효하다.
    Span<const StreamedTextureChange> Changes() const noexcept {
        return changes_.View();
    }

    // 더 바뀔 것이 없는지다: 진행 중인 전송과 넣지 않은 변경이 없고, 고정 목표에 모두 닿았고(실패한
    // 것은 뺀다), 마지막 변경과 마지막 Tick의 관찰 지점으로 한 계산이 새 요청을 내지 않았고, 곧
    // 숨은 것으로 바뀔 물체도 곧 돌아올 예산도 없고, 관찰 지점이 있는 World에 다시 그려야 하는
    // 사용자(TakeSharperTextures)도 없다. 화면이 멈춘 뒤 30여 프레임(비스트리밍 메모리가
    // 줄었으면 70여 프레임) 안에 참이 된다. 화면 시험과 썸네일이
    // 이것을 기다린다. 카메라나 물체가 움직이면 끝내 참이 되지 않을 수 있으므로 기다리는 쪽이
    // 상한을 둔다. 움직이는 장면에서는 SettlingTextures를 쓴다.
    bool IsSettled() const noexcept;

    // 새로 쓰기 시작한 뒤 필요한 mip이 아직 다 올라오지 않은 텍스처의 수다(Docs/Design/
    // TextureStreaming 5.7.7·5.8.2절). 한 번 다 올라온 텍스처는 카메라가 다가와도 다시 세지 않는다.
    // 그래서 움직이는 장면에서도 0이 된다. 읽지 못한 텍스처는 세지 않고, 메모리가 모자란 동안에는
    // 0이다. 반사 캡처처럼 그림을 한 번 남기는 쪽이 이것을 기다린다.
    //
    //   if (streamer.SettlingTextures(world) == 0 || ++waited > MaxFrames) { 찍는다. }
    //
    // 매 프레임 새 텍스처를 쓰기 시작하는 장면에서는 0이 되지 않을 수 있으므로 상한을 둔다.
    //
    // world를 주면 그 World가 쓰는 것과, 자리를 모르는 사용자가 쓰는 것을 센다. 그 World에 아직
    // 관찰 지점이 없으면 필요한 크기를 모르므로 계속 센다. 인자가 없으면 관찰 지점이 있는 모든
    // World를 센다(하나도 없으면 모든 World). 한 텍스처를 여러 World가 쓰면 World마다 센다.
    //
    // 정해진 크기로 그리는 사용자(TextureUseKind::FixedSize)가 텍스처를 기다리거나 아직 다시 그리지
    // 않았으면 하나로 더 센다.
    uint32 SettlingTextures() const noexcept;
    uint32 SettlingTextures(uint32 world) const noexcept;

    // texture가 위의 뜻으로 마지막에 다 올라온 때의 번호다. 그때 mip이 늘지 않았으면 그대로다. 0은
    // 아직 없음이거나 모르는 텍스처다. 텍스처로 모양을 그려 두는 쪽(그림자 캐시)이 적어 둔 번호와
    // 견줘 다시 그린다. handle은 바뀌지 않으므로 이것으로만 안다.
    uint64 SettledRevisionOf(AssetId texture) const noexcept;
    // 모든 텍스처의 그 번호 가운데 가장 나중 것이다. 바뀌지 않았으면 텍스처마다 묻지 않아도 된다.
    uint64 SettledRevision() const noexcept {
        return settledRevision_;
    }

    // 모든 전송을 취소하고 끝날 때까지 기다린 뒤 등록과 기록을 지운다. handle은 놓지 않는다. 렌더
    // lane이 멈추기 전에 부른다. 두 번째 호출은 무동작이다.
    void Shutdown() noexcept;

    TextureStreamerStats Stats() const noexcept;
    // 마지막 계산이 텍스처에 내린 결정이다(진단). 계획에 없으면 NotFound, 죽은 id는
    // StaleHandle이다. 계산 작업이 도는 동안에는 끝나기를 기다린다.
    Result<streaming::TextureResidency> FindResidency(StreamedTextureId texture) noexcept;
    // 등록한 텍스처마다 지금 상태를 하나씩 states 뒤에 더한다. 화면 검사와 진단 목록이 쓴다. 계산
    // 작업이 도는 동안에는 끝나기를 기다리므로 매 프레임 부르지 않는다. 오류: 할당 실패
    // OutOfMemory(states는 그대로다).
    //
    //   Array<StreamedTextureState> states(allocator);
    //   if (textures.Streamer().AppendStates(states)) { 목록을 적는다. }
    Result<void> AppendStates(Array<StreamedTextureState>& states) noexcept;

private:
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();
    // World를 모르는 사용자의 AssetWorldRow::world다. World의 번호는 uint32라 겹치지 않는다.
    static constexpr uint64 Anywhere = NumericLimits<uint64>::Max();

    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept {
            return Hash<Guid>{}(id.value);
        }
    };

    // 전송을 시작하려 한 결과다. Later면 이번 프레임에는 더 시작하지 않는다(staging이나 메모리가
    // 모자란다). Failed면 다시 해도 안 되는 것이고 실패를 이미 적었다.
    enum class TransferStart : uint8 {
        Started,
        Later,
        Failed
    };

    // 장치 메모리가 모자라 실패한 올림과 내림이다. 읽지 못한 mip의 실패와 따로 둔다: 이것은
    // 메모리가 돌아오면 풀린다.
    struct MemoryShortage {
        // 실패한 올림의 가장 작은 목표다. 0이면 없다.
        uint32 growthMips = 0;
        // 이어서 실패한 수와, 다시 해 볼 때까지 남은 Tick 수다. 수가 MaxGrowthFailures가 되면
        // 상한을 올릴 때까지 다시 하지 않는다.
        uint32 growthFailures = 0;
        uint32 growthRest = 0;
        uint32 shrinkFailures = 0;
        uint32 shrinkRest = 0;
        // 고정 목표의 실패(fixedFailed, optionalFailed)가 이것 때문이다.
        bool stopsFixed = false;
        bool stopsOptional = false;
        // shortTextures_에 들어 있다.
        bool listed = false;
    };

    // 등록 하나다.
    struct TextureRow {
        StreamedTextureDesc desc;
        uint32 asset = NoIndex;
        uint32 residentMips = 0;
        // 진행 중인 전송이다. transferring이 참일 때만 뜻이 있다.
        streaming::MipTransferHandle transfer;
        uint32 requestedMips = 0;
        bool transferring = false;
        // 고정 목표로 올리다 실패했다.
        bool fixedFailed = false;
        // 선택 mip을 올리다 실패했다. 다시 시도하게 할 때까지 선택 mip이 없는 것으로 본다.
        bool optionalFailed = false;
        // waitingFixed_에 들어 있다.
        bool waitingFixed = false;
        // 계획에 알릴 실패다. 0이면 없다.
        uint32 failedMips = 0;
        // 계획이 적어 둔 실패도 지워야 한다.
        bool forgetsPlanFailures = false;
        // 장치 메모리가 모자라 못 한 일이다.
        MemoryShortage shortage;
        // 계획에 등록한 핸들이다. planned가 참일 때만 뜻이 있다.
        streaming::StreamingTextureHandle planHandle;
        bool planned = false;
        // 아직 계획에 넣지 못한 새 판이 대신 읽는, 옛 판의 계획 핸들이다. 옛 판의 등록을 지워도
        // 다음 계산을 시작할 때까지는 살아 있다. 없으면 무효다.
        streaming::StreamingTextureHandle previousPlan;
        bool dirty = false;
        // 등록한 뒤 desc(재지 않는 사용자 포함)가 바뀌었다.
        bool descChanged = false;
        // fixedBytes_와 tailBytes_에 더해 둔 바이트다.
        uint64 countedBytes = 0;
        uint64 countedTailBytes = 0;
    };

    // 등록이나 기록이 가리키는 에셋 하나다. 둘 다 없으면 지운다.
    struct AssetRow {
        AssetId id;
        StreamedTextureId primary;
        // 이 에셋의 등록 수다(primary가 아닌 것 포함).
        uint32 textures = 0;
        // 자리를 모르는 사용자와, 모든 mip을 요구하는 쓰임의 수다.
        uint32 unmeasured = 0;
        uint32 fullMips = 0;
        // 크기를 정한 쓰임(FixedSize)의 수다.
        uint32 fixedSizes = 0;
        // unmeasured와 fullMips의 합이 0에서 늘어난 때의 changeSerial_이다. 이보다 앞선 계산은 모든
        // mip을 요구하지 않았다.
        uint64 wholeSerial = 0;
        uint32 firstUse = NoIndex;
        // 이 에셋을 쓰는 World마다 하나다(AssetWorldRow).
        uint32 firstWorld = NoIndex;
        // 마지막으로 다 올라왔을 때의 번호다(SettledRevisionOf).
        uint64 settledRevision = 0;
    };

    // World 하나가 에셋 하나를 쓰는 것이다. 그 World에서 새로 쓰기 시작하면 다 올라올 때까지
    // 지켜본다.
    struct AssetWorldRow {
        uint32 asset = NoIndex;
        uint32 nextOfAsset = NoIndex;
        // World의 번호다. 자리를 모르는 사용자는 Anywhere다.
        uint64 world = 0;
        // 쓰임(Anywhere면 사용자)의 수다. 0이 되면 지운다.
        uint32 users = 0;

        // 지켜보는 중인가다. 참이면 watchedWorlds_에 들어 있다. 아래는 참일 때만 뜻이 있다.
        bool watched = false;
        // 쓰기 시작한 때의 changeSerial_이다(그것을 볼 계산이 시작하기 전에 또 바뀌면 그때다).
        // 이보다 앞선 계산은 그 크기를 모른다.
        uint64 serial = 0;
        // 그 계산이 시작한 뒤에 또 새로 쓰기 시작했거나 등록이 바뀐 마지막 때다. 0이면 없다.
        uint64 nextSerial = 0;
        // 그때 있던 mip 수다.
        uint32 startMips = 0;
        // 상주해야 하는 mip 수다. UseRow::wantedMips와 같다.
        uint32 wantedMips = 0;
    };

    struct UseRow {
        uint32 user = NoIndex;
        uint32 asset = NoIndex;
        uint32 assetWorld = NoIndex;
        float texelFactor = 0.0f;
        TextureUseKind kind = TextureUseKind::Measured;
        // 필요한 만큼 올라온 적이 있다(IsUserSettled).
        bool settled = false;
        // settled가 되려면 상주해야 하는 mip 수다. 0이면 아직 모른다. 줄기만 한다.
        uint32 wantedMips = 0;
        // FixedSize일 때만 뜻이 있다. 마지막으로 그린 때의 mip 수와, 그 뒤로 가장 적었던 수다. 자기
        // 크기로 자르지 않은 값이다: 크기는 나중에 바뀔 수 있다.
        uint32 drawnMips = 0;
        uint32 lowestMips = 0;
        bool dirty = false;
        // 계획에 넣은 기록과 그 텍스처다. planned가 참일 때만 뜻이 있다.
        bool planned = false;
        streaming::TextureUseHandle planHandle;
        streaming::StreamingTextureHandle planTexture;
        // 같은 에셋의 기록과, 같은 사용자의 기록을 잇는다.
        uint32 previousOfAsset = NoIndex;
        uint32 nextOfAsset = NoIndex;
        uint32 nextOfUser = NoIndex;
    };

    struct UserRow {
        TextureUserPlace place;
        uint32 world = 0;
        uint32 firstUse = NoIndex;
        // 새 텍스처를 쓰기 시작했을 때의 changeSerial_이다. 이보다 앞선 계산은 그 크기를 모른다.
        uint64 usesSerial = 0;
        // watchedUsers_에 들어 있다.
        bool watched = false;
        // 아래 둘은 크기를 정한 쓰임(FixedSize)이 있는 사용자만 쓴다. 참인 동안 watched도 참이다.
        // 텍스처가 자리 잡기를 기다린다.
        bool settling = false;
        // 자리 잡았고, 전에 그린 것보다 선명해졌다. TakeSharperTextures가 가져간다.
        bool sharper = false;
    };

    struct PinRow {
        TexturePinDesc desc;
        // 남은 Tick 수다. desc.frames가 0이면 쓰지 않는다.
        uint32 framesLeft = 0;
        // 아래의 결정이 본 등록이다. 지금의 primary 등록과 다르면 아직 정하지 않은 것이다.
        StreamedTextureId decided;
        uint32 mips = 0;
        // 다음 계산은 이것을 보고, 우선순위가 같으면 이미 승인된 것을 먼저 승인한다.
        bool approved = false;
        bool failed = false;
        bool wasApproved = false;
    };

    // 도는 계산에 넣은 pin이다.
    struct CyclePin {
        TexturePinId pin;
        StreamedTextureId texture;
    };

    // 큐가 진행하는 전송 하나다. 등록을 지운 뒤에도 결과를 받을 때까지 남는다.
    struct ActiveTransfer {
        uint32 texture = NoIndex;
        // 고정 목표의 전송이 끝날 때까지 새 텍스처와 함께 있는 옛 텍스처의 바이트다. 계획의
        // 전송이면 0이다.
        uint64 fixedBytes = 0;
        // 시작할 때의 DeviceMemoryPressure::Generation이다.
        uint32 pressureGeneration = 0;
    };

    // ---- 표 ----
    static bool IsPlaceValid(const TextureUserPlace& place) noexcept;
    static bool AreUsesValid(Span<const TextureUse> uses) noexcept;
    Result<uint32> FindOrAddAsset(AssetId id) noexcept;
    void ReleaseAssetIfUnused(uint32 asset) noexcept;
    Result<uint32> AddUses(uint32 user, Span<const TextureUse> uses) noexcept;
    void RemoveUses(uint32 first) noexcept;
    // world가 asset을 쓰는 행을 찾거나 만들고 사용자 하나를 센다. 오류: 할당 실패.
    Result<uint32> AddAssetWorld(uint32 asset, uint64 world) noexcept;
    // 사용자 하나를 뺀다. 마지막이면 행을 지운다.
    void RemoveAssetWorld(uint32 assetWorld) noexcept;
    // 자리를 모르는 사용자가 생기거나 없어졌다. 등록의 설정을 다시 넣게 한다.
    void NoteUnmeasuredChanged(uint32 asset) noexcept;
    // 새 목록 first에, 옛 목록 previous도 쓰던 텍스처의 기다림과 계획 기록을 옮긴다. 새 텍스처가
    // 있으면 참이다.
    bool InheritUses(uint32 first, uint32 previous) noexcept;
    // 새 판 row가 계획에 들어갈 때까지 옛 판 previous의 결정을 읽게 한다. mip 구성이 같을 때만이다.
    static void InheritPlan(const TextureRow& previous, TextureRow& row) noexcept;
    // 목표나 상주 mip 수, 전송이 바뀐 등록이다. 다음 계산에 넣고 바이트의 합을 고친다.
    void MarkTexture(uint32 index) noexcept;
    // 등록이 계획의 예산에서 빼는 바이트다. 계획이 정하는 등록이면 0이다.
    uint64 FixedBytesOf(const TextureRow& row) const noexcept;
    void MarkUse(uint32 index) noexcept;
    void MarkUsesOfAsset(uint32 asset) noexcept;
    uint32 IndexOf(StreamedTextureId texture) const noexcept;

    // ---- 다 올라왔는지 ----
    // row가 필요한 만큼 올라왔거나 더 올릴 수 없는가다. serial은 그 쓰임이 생긴 때의
    // changeSerial_이고, wantedMips는 필요한 mip 수의 기억이다(처음에는 0, 줄기만 한다). 계산이
    // 도는 동안에는 계획을 읽지 못하므로 거짓일 수 있다.
    bool HasReached(const TextureRow& row, uint64 serial, uint32& wantedMips) const noexcept;
    bool IsUseSettled(UseRow& use, const UserRow& user) const noexcept;
    bool SettleUses(UserRow& user) noexcept;
    // 계산을 거둔 뒤에 부른다. 기다리는 사용자를 새 결정과 견준다.
    void SettleWatchedUsers() noexcept;
    // IsUserSettled가 거짓이었거나, 크기를 정한 쓰임을 기다리는 사용자를 지켜본다.
    void WatchUser(uint32 user) noexcept;

    static bool HasViewpoint(Span<const streaming::StreamingViewpoint> viewpoints,
                             uint64 world) noexcept;

    // ---- 정해진 크기로 그리는 사용자(TextureStreamerFixedSize.cpp) ----
    // mips 가운데 use의 크기에 드는 mip 수다.
    static uint32 UsefulMips(const TextureRow& row, const UseRow& use, uint32 mips) noexcept;
    // 목록을 새로 받은 사용자다. 크기를 정한 쓰임이 있으면 기다린다.
    void StartFixedSizes(uint32 user) noexcept;
    // 등록의 상주 mip 수가 previousMips에서 바뀌었다.
    void NoteFixedSizeMips(const TextureRow& row, uint32 previousMips) noexcept;
    // 에셋의 등록이 바뀌었다. 내용이 다른 텍스처이므로 그린 적이 없는 것으로 친다.
    void ForgetDrawnMips(uint32 asset) noexcept;
    // 사용자의 텍스처를 모두 다시 기다린다. 이미 기다리는 중이면 그대로다.
    void WaitForFixedSizes(uint32 user) noexcept;
    bool HasSharperTextures(const UserRow& user) const noexcept;
    // 기다리거나 다시 그려야 하는 사용자의 수다. 인자가 없으면 관찰 지점이 있는 World를 모두 센다
    // (하나도 없으면 모든 World).
    uint32 FixedSizeUsersLeft() const noexcept;
    uint32 FixedSizeUsersLeft(uint32 world) const noexcept;
    static bool HasUses(const AssetRow& asset) noexcept;
    // World 하나가 에셋을 새로 쓰기 시작했거나, 쓰던 에셋의 등록이 바뀌었다. 다 올라올 때까지
    // 지켜본다. 이미 지켜보는 중이고 그 계산이 시작했으면, 그것이 끝난 뒤 한 번 더 본다.
    void WatchWorld(uint32 assetWorld) noexcept;
    // 에셋의 등록이 바뀌었다. 그 에셋을 쓰는 모든 World가 지켜본다.
    void WatchAsset(uint32 asset) noexcept;
    // 지켜보는 것 하나를 새 결정과 견준다. 참이면 그만 지켜본다.
    bool StepWatch(AssetWorldRow& watch) noexcept;
    // SettleWatchedUsers와 같은 때에 부른다.
    void SettleWatchedWorlds() noexcept;
    // 메모리가 모자라 언제 올라올지 모르는가다.
    bool IsShort() const noexcept {
        return shortTicks_ != 0 || planFailureLogged_ || deviceLost_;
    }

    // ---- 목표 ----
    // 둘 다 그룹의 상한에서 자른 값이다.
    uint32 RequiredMips(const TextureRow& row) const noexcept;
    uint32 AvailableMips(const TextureRow& row) const noexcept;
    // 전에 실패해 멈춘 mip을 다시 시도하게 한다. 계획이 적어 둔 것은 다음 계산을 시작할 때 지운다.
    static void ForgetFailures(TextureRow& row) noexcept;
    // 진행 중인 전송이 끝나도 남아 있을 mip 수다.
    static uint32 KeptMipsOf(const TextureRow& row) noexcept;
    // 고정 목표다. 계획이 정하는 등록이면 0이다.
    uint32 FixedTarget(const TextureRow& row) const noexcept;
    // 목표의 방법이나 값이 바뀐 뒤 부른다.
    void UpdateTarget(uint32 index) noexcept;

    // ---- pin ----
    // pin이 가리키는 에셋의 primary 등록이다. 없으면 NoIndex다.
    uint32 PinnedTexture(const PinRow& pin) const noexcept;
    // 고정 목표인 등록의 pin을 바로 정한다. 나머지는 그대로다.
    void DecideFixedPin(PinRow& pin) const noexcept;
    // Tick마다 부른다. 기한이 지난 pin을 지우고, 고정 목표인 등록의 것을 정한다.
    void StepPins() noexcept;
    // 도는 계산의 입력을 만든다. 할당에 실패하면 거짓이다.
    bool ListCyclePins() noexcept;
    void CollectPins() noexcept;

    // ---- 장치 메모리(TextureStreamerMemory.cpp) ----
    // 이어서 이만큼 실패하면 내릴 것이 더 없다고 보고 그만 올린다.
    static constexpr uint32 MaxGrowthFailures = 3;
    // 스트리밍 텍스처가 쓸 수 있는 장치 메모리다. 앞의 것은 배운 상한을 넣지 않은 값이다.
    streaming::StreamingRoom PlannedRoom() const noexcept;
    streaming::StreamingRoom Room() const noexcept;
    // 전송하는 동안의 상한이다.
    uint64 MemoryCeiling() const noexcept;
    // 장치가 새 텍스처를 만들지 못했다. 상한을 낮추고, 쉬었다가 다시 하게 한다.
    void NoteDeviceFull(uint32 index, const streaming::MipTransferResult& result,
                        uint32 generation) noexcept;
    void NoteGrowthFailure(uint32 index, uint32 targetMips) noexcept;
    void NoteShrinkFailure(TextureRow& row, uint32 targetMips) noexcept;
    // 등록의 장치 메모리 실패를 잊는다.
    static void ForgetShortage(TextureRow& row) noexcept;
    static void ForgetShrinkFailure(TextureRow& row) noexcept;
    // 전송이 성공했다. 그만큼은 된다는 뜻이다.
    void SettleShortage(TextureRow& row) noexcept;
    // 계획에 줄 값이다.
    static streaming::TextureMemoryLimit MemoryLimitOf(const TextureRow& row) noexcept;
    // Tick마다 부른다. 쉬는 때를 세고, 한동안 실패가 없으면 상한을 올린다.
    void StepShortages() noexcept;
    // 실패한 내림이 아직 필요한지 새 계획으로 다시 본다. 쓸 데가 없어진 실패는 잊는다.
    void FindStuckShrinks() noexcept;
    // 장치를 잃었는지 본다. 처음 알았을 때 한 번 적는다.
    bool CheckDeviceLost() noexcept;

    // ---- 전송 ----
    void CollectTransfers() noexcept;
    // 메모리에 자리가 있어 전송을 시작해도 되는지다(Docs/Design/TextureStreaming 5.10.3절).
    bool Admits(const TextureRow& row, uint32 targetMips, bool fixed) noexcept;
    // fixed는 고정 목표의 전송이다. urgent면 다른 텍스처의 읽기보다 먼저 읽는다.
    TransferStart StartTransfer(uint32 index, uint32 targetMips, bool fixed, bool urgent) noexcept;
    void ReportChange(uint32 index, ErrorCode error) noexcept;
    TransferStart FailTransfer(uint32 index, uint32 targetMips, ErrorCode error) noexcept;
    // 거짓이면 staging이나 메모리가 모자라 멈췄거나 쉬는 중이다. 내리지 못한 텍스처가 있으면
    // 새로 올리지 않는다.
    bool StartFixedTransfers() noexcept;
    void CancelRequested() noexcept;
    // 모두 시작했으면 참이다. 그 사이 뜻이 없어진 요청은 시작한 것으로 친다.
    bool StartRequests(Span<const streaming::MipTransferRequest> requests) noexcept;
    // 계획의 핸들이 가리키는 등록이다. 그 사이 지웠거나 고정 목표가 되었으면 NoIndex다.
    uint32 FindPlanned(streaming::StreamingTextureHandle texture) const noexcept;

    // ---- 계산 ----
    // 관찰 지점을 옮겨 적는다. 전과 다르면 변경으로 센다. 할당에 실패하면 거짓이다.
    bool StoreInput(const TextureStreamerInput& input) noexcept;
    void RunCycle() noexcept;
    // 계산 작업을 도로 가져오거나 끝나기를 기다린다.
    void StopCycleTask() noexcept;
    void WaitForCycle() noexcept;
    // 거둘 Tick이면 끝나기를 기다려 거두고 참을 돌려준다.
    bool CollectCycle() noexcept;
    // 바뀐 것이 없어도 프레임이 지나는 것만으로 마지막 계산의 결과가 바뀌는지다.
    bool ChangesWithTime() const noexcept;
    void StartCycle(const TextureStreamerInput& input) noexcept;
    // 쓸 수 있는 장치 메모리를 새로 구한다. 바뀌었으면 변경으로 센다.
    void UpdateDeviceBytes() noexcept;
    // 모아 둔 변경을 계획에 넣는다. 메모리가 모자라면 거짓이고, 넣지 못한 것은 다음에 다시 한다.
    bool SyncPlan() noexcept;
    bool SyncTexture(uint32 index) noexcept;
    bool SyncUse(uint32 index) noexcept;
    // 계획이나 전송을 준비하지 못한 까닭을 적는다. 다시 성공할 때까지 한 번만 적는다.
    void LogPlanFailure(ErrorCode error) noexcept;
    // 전송의 메모리가 모자란 것을 적는다. 로그는 다시 성공할 때까지 한 번이다.
    void NoteTransferShortage(ErrorCode error) noexcept;

    Allocator& allocator_;
    WorkerScheduler* scheduler_ = nullptr;
    render::RenderLane& lane_;
    graphics::Device& device_;
    TextureMipProvider& provider_;
    streaming::ResidencySettings settings_;
    float boost_ = 1.0f;
    uint32 mipBias_ = 0;
    streaming::TextureGroupLevels groupLevels_;
    // 계산 작업이 도는 동안(cycleRunning_)에는 만지지 않는다.
    streaming::ResidencyPlanner planner_;
    streaming::MipTransferQueue transfers_;

    SlotArray<TextureRow> textures_;
    SlotArray<AssetRow> assets_;
    SlotArray<AssetWorldRow> assetWorlds_;
    SlotArray<UserRow> users_;
    SlotArray<UseRow> uses_;
    HashMap<AssetId, uint32, AssetIdHash> assetIndices_;
    SlotArray<PinRow> pins_;

    // 계획에 넣을 변경이다. 등록이나 기록을 더할 때 자리를 미리 잡으므로 넣는 일은 실패하지 않는다.
    Array<uint32> dirtyTextures_;
    Array<uint32> dirtyUses_;
    Array<streaming::StreamingTextureHandle> removedTextures_;
    Array<streaming::TextureUseHandle> removedUses_;
    // 고정 목표에 닿지 못한 등록이다(들어온 순서).
    Array<StreamedTextureId> waitingFixed_;
    // 장치 메모리가 모자라 못 한 일이 있는 등록이다.
    Array<StreamedTextureId> shortTextures_;
    // IsUserSettled가 거짓이었거나, 정해진 크기로 그리면서 기다리거나 다시 그려야 하는 사용자다.
    Array<TextureUserId> watchedUsers_;
    // 지켜보는 AssetWorldRow다.
    Array<SlotHandle> watchedWorlds_;
    // 계획의 자리 번호를 등록의 자리 번호로 바꾼다.
    Array<uint32> texturesByPlan_;
    // 전송의 자리 번호로 찾는다.
    Array<ActiveTransfer> activeTransfers_;

    Array<streaming::MipTransferResult> results_;
    Array<StreamedTextureChange> changes_;
    // 마지막 Tick의 입력이다.
    Array<streaming::StreamingViewpoint> viewpoints_;
    uint64 nonStreamingBytes_ = 0;

    // 풀을 장치 메모리에 맞추는 값이다.
    streaming::DeviceBudgetSettings deviceSettings_;
    streaming::DeviceMemoryBudget deviceBudget_;
    // 마지막으로 물은 값과, 다시 물을 때까지 남은 Tick 수다.
    uint64 deviceBudgetBytes_ = 0;
    uint32 deviceBudgetTicks_ = 0;
    // 계획에 줄 값이다.
    uint64 deviceBytes_ = streaming::UnknownDeviceBytes;

    // 마지막 계산을 시작한 뒤로 지난 Tick 수와, 도는 계산에 준 수다. 계산을 쉬는 동안은 세지
    // 않는다.
    uint32 elapsedFrames_ = 0;
    uint32 cycleElapsedFrames_ = 0;

    // 도는 계산의 입력이다. 그동안의 Tick이 viewpoints_를 바꾸므로 따로 둔다.
    Array<streaming::StreamingViewpoint> cycleViewpoints_;
    streaming::ResidencyInput cycleInput_;
    // 순서가 같다.
    Array<streaming::ResidencyPin> cyclePins_;
    Array<CyclePin> cyclePinOwners_;
    // 작업이 없는데 cycleRunning_이면 거두는 Tick이 바로 계산한다.
    WorkerTaskHandle cycleTask_;
    // 계산을 거둘 때까지 남은 Tick 수다.
    uint32 cycleTicks_ = 0;
    bool cycleRunning_ = false;
    // 계산이 끝났는지와 그 오류다. 작업이 쓰고, 작업을 기다린 뒤에 읽는다.
    bool cycleDone_ = false;
    ErrorCode cycleError_ = ErrorCode::None;
    // 변경마다 는다. 계산이 마지막 변경을 보았는지 이것으로 안다.
    uint64 changeSerial_ = 1;
    uint64 cycleSerial_ = 0;
    // 성공한 마지막 계산이 본 변경이다.
    uint64 finishedSerial_ = 0;
    uint64 cyclesStarted_ = 0;
    // 새 요청을 내지 않은 마지막 계산이 본 변경이다. 요청을 낸 계산을 거두면 0이 된다.
    uint64 settledSerial_ = 0;
    streaming::ResidencyStats planStats_;
    // 계획에 등록된 텍스처의 수다.
    usize plannedTextures_ = 0;
    // 고정 목표인 등록을 목표까지 올린 바이트의 합이다. 계산할 때마다 등록을 모두 훑지 않게 바뀔 때
    // 고친다.
    uint64 fixedBytes_ = 0;
    // ActiveTransfer::fixedBytes의 합이다(지운 등록의 것도 끝날 때까지 센다).
    uint64 fixedTransferBytes_ = 0;
    // fixedBytes_가 마지막으로 는 때의 changeSerial_이다.
    uint64 fixedSerial_ = 0;
    // 계획이 정하는 등록의 꼬리를 합친 바이트다. 계획이 아무리 줄여도 남는다.
    uint64 tailBytes_ = 0;
    // 장치가 실제로 받아 준 양에서 배운 상한이다.
    streaming::DeviceMemoryPressure pressure_;
    uint64 deviceMemoryFailures_ = 0;
    // 쉬었다가 다시 올릴 등록의 수다.
    usize memoryRests_ = 0;
    // 장치 메모리가 모자라 실패했고 아직 필요한 내림이 있다. 성공할 때까지 새로 올리지 않는다.
    bool isShrinkStuck_ = false;
    // 마지막 계산의 내림이 남았다: 시작하지 못했거나, 계산이 상한 때문에 다음으로 미뤘다.
    bool shrinksLeft_ = false;
    // 마지막으로 본 TextureStreamingSettings::retryRequests다.
    uint32 retryRequests_ = 0;
    // 메모리 부족으로 끝난 전송 뒤에 새 올림을 쉬는, 남은 Tick 수다.
    uint32 retryTicks_ = 0;
    // 전송의 메모리가 모자란 적이 있는 뒤로 남은 Tick 수다. 이 동안은 언제 올라올지 모르므로
    // 기다리지 않는다(IsUserSettled). 전송이 끝나면 0이 된다.
    uint32 shortTicks_ = 0;
    // 마지막으로 준 AssetRow::settledRevision이다.
    uint64 settledRevision_ = 0;
    uint64 sharperRevision_ = 0;
    uint32 enabledChanges_ = 0;
    bool enabled_ = false;
    bool shutDown_ = false;
    bool planFailureLogged_ = false;
    bool transferFailureLogged_ = false;
    bool settingsFailureLogged_ = false;
    bool deviceBudgetFailureLogged_ = false;
    bool tailFailureLogged_ = false;
    bool deviceLost_ = false;
};

} // namespace rocks
