#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Math/Color.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeChannelData.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelStore.h>
#include <Plume/PlumeChannelValue.h>
#include <Plume/PlumeParticleId.h>

namespace rocks {

class PlumeChannelSubsystem;

// writer·reader가 subsystem이 살아 있는지 보는 공유 창이다(구현 세부 — subsystem이 Deinitialize에서
// owner를 비운다).
struct PlumeChannelLife {
    PlumeChannelSubsystem* owner = nullptr;
};

// 채널 변수 하나를 가리키는 writer·reader 공통 자리다(구현 세부).
struct PlumeChannelAccessTarget {
    SharedPtr<PlumeChannelLife> life;
    // 처리기의 만든 차례 번호(다시 만들면 바뀐다 — 옛 것은 StaleHandle)와 그 처리기 안 자료 번호다.
    uint64 handler = 0;
    uint32 data = 0;
};

// 효과 채널에 원소를 쓰는 값 객체다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.7절 — UE UNiagaraDataChannelWriter·FNDCWriterBase).
// PlumeChannelSubsystem::BeginWrite가 준다. 잡은 원소 count개(0으로 채움)에 index 0…count−1로
// 쓴다. 다음 소비(다음 tick 단계 시작)에서 채널로 가고, 그 뒤의 Set은 StaleHandle이다.
//
// 사용 예:
//   auto writer = channels->BeginWrite(impacts, context, 2, PlumeChannelVisibility::All);
//   if (writer) {
//       (void)writer.Value().SetPosition("Position", 0, hitA);
//       (void)writer.Value().SetPosition("Position", 1, hitB);
//   }
//   // 이름을 한 번 찾아 두고 쓰기(UE FNDCVarWriter):
//   auto slot = writer.Value().Find("Position", PlumeChannelValueKind::Position);
//
// Set 오류: 빈 writer·subsystem이 끝남 WrongContext, 처리기가 다시 만들어짐·소비·프레임 시작 뒤
// StaleHandle, index가 [0, Num()) 밖 InvalidArgument, 이름 판에서 없는 이름 NotFound, 타입이
// 다르면 TypeMismatch(이름마다 writer에 한 번 Warning — PUD580).
//
// 스레드: World 게임 스레드 전용이다. 복사하지 않고 옮긴다.
class ROCKS_ENGINEPLUME_API PlumeChannelWriter {
public:
    // 빈 writer다(Num 0, Set은 WrongContext).
    PlumeChannelWriter() noexcept;
    PlumeChannelWriter(Allocator& allocator, PlumeChannelAccessTarget target,
                       PlumeChannelData::WriteSpan span) noexcept;

    PlumeChannelWriter(const PlumeChannelWriter&) = delete;
    PlumeChannelWriter& operator=(const PlumeChannelWriter&) = delete;
    PlumeChannelWriter(PlumeChannelWriter&& other) noexcept;
    PlumeChannelWriter& operator=(PlumeChannelWriter&& other) noexcept;

    // 쓸 수 있는 원소 수다(UE Num은 모으는 버퍼 전체 수였다). 빈 writer는 0이다.
    int32 Num() const noexcept;

    // 변수를 찾는다. 오류: 빈·낡은 writer(위와 같다), NotFound, TypeMismatch(Warning 없음 — 찾기는
    // 없는 변수를 괜찮게 여길 수 있다, UE FNDCVarWriterOptional).
    Result<PlumeChannelSlot> Find(StringView name, PlumeChannelValueKind kind) const noexcept;

    Result<void> SetFloat(PlumeChannelSlot slot, int32 index, double value) noexcept;
    Result<void> SetVec2(PlumeChannelSlot slot, int32 index, const Vec2d& value) noexcept;
    Result<void> SetVec3(PlumeChannelSlot slot, int32 index, const Vec3d& value) noexcept;
    Result<void> SetVec4(PlumeChannelSlot slot, int32 index, const Vec4d& value) noexcept;
    Result<void> SetQuat(PlumeChannelSlot slot, int32 index, const Quatd& value) noexcept;
    Result<void> SetColor(PlumeChannelSlot slot, int32 index, const LinearColor& value) noexcept;
    Result<void> SetInt(PlumeChannelSlot slot, int32 index, int32 value) noexcept;
    Result<void> SetBool(PlumeChannelSlot slot, int32 index, bool value) noexcept;
    Result<void> SetId(PlumeChannelSlot slot, int32 index, const PlumeParticleId& value) noexcept;
    Result<void> SetPosition(PlumeChannelSlot slot, int32 index, const Vec3d& value) noexcept;

    Result<void> SetFloat(StringView name, int32 index, double value) noexcept;
    Result<void> SetVec2(StringView name, int32 index, const Vec2d& value) noexcept;
    Result<void> SetVec3(StringView name, int32 index, const Vec3d& value) noexcept;
    Result<void> SetVec4(StringView name, int32 index, const Vec4d& value) noexcept;
    Result<void> SetQuat(StringView name, int32 index, const Quatd& value) noexcept;
    Result<void> SetColor(StringView name, int32 index, const LinearColor& value) noexcept;
    Result<void> SetInt(StringView name, int32 index, int32 value) noexcept;
    Result<void> SetBool(StringView name, int32 index, bool value) noexcept;
    Result<void> SetId(StringView name, int32 index, const PlumeParticleId& value) noexcept;
    Result<void> SetPosition(StringView name, int32 index, const Vec3d& value) noexcept;

private:
    // 지금 쓸 자료다. 오류는 Set 오류와 같다.
    Result<PlumeChannelData*> Data() const noexcept;
    Result<void> Write(PlumeChannelSlot slot, int32 index, PlumeChannelValueKind kind,
                       const void* values) noexcept;
    Result<void> WriteNamed(StringView name, int32 index, PlumeChannelValueKind kind,
                            const void* values) noexcept;

    Allocator* allocator_ = nullptr;
    PlumeChannelAccessTarget target_;
    PlumeChannelData::WriteSpan span_;
    // Warning을 낸 이름이다(이름마다 한 번).
    Array<String> warned_;
};

// 효과 채널의 game 원소를 읽는 값 객체다(12.14.7절 — UE UNiagaraDataChannelReader).
// PlumeChannelSubsystem::BeginRead가 준다. 읽을 때의 자료를 본다: 지금 프레임 reader의 Num은
// 소비마다 늘고 프레임 시작에 0이 된다. 이전 프레임 reader는 프레임 시작에 바로 앞 프레임 수가
// 된다.
//
// 사용 예:
//   auto reader = channels->BeginRead(impacts, context, false);
//   for (int32 index = 0; reader && index < reader.Value().Num(); ++index) {
//       auto where = reader.Value().GetPosition("Position", index);
//   }
//
// Get 오류: Set과 같다(소비로 낡지는 않는다. 처리기가 다시 만들어지면 StaleHandle).
//
// 스레드: World 게임 스레드 전용이다. 복사하지 않고 옮긴다.
class ROCKS_ENGINEPLUME_API PlumeChannelReader {
public:
    // 빈 reader다(Num 0, Get은 WrongContext).
    PlumeChannelReader() noexcept;
    PlumeChannelReader(Allocator& allocator, PlumeChannelAccessTarget target,
                       bool previousFrame) noexcept;

    PlumeChannelReader(const PlumeChannelReader&) = delete;
    PlumeChannelReader& operator=(const PlumeChannelReader&) = delete;
    PlumeChannelReader(PlumeChannelReader&& other) noexcept;
    PlumeChannelReader& operator=(PlumeChannelReader&& other) noexcept;

    // 읽을 수 있는 원소 수다. 빈·낡은 reader는 0이다.
    int32 Num() const noexcept;
    bool PreviousFrame() const noexcept;

    Result<PlumeChannelSlot> Find(StringView name, PlumeChannelValueKind kind) const noexcept;

    // [first, first + count) 원소를 복사한 reader다(구독 알림의 사본 — 12.14.9절). 사본의 번호는
    // 0부터 count − 1이고 처리기가 다시 만들어지거나 프레임이 지나도 그대로다. 오류: 이 reader가
    // 못 읽음(그 오류), 범위 밖·count 음수 InvalidArgument, OutOfMemory.
    Result<PlumeChannelReader> Snapshot(int32 first, int32 count) const noexcept;

    Result<double> GetFloat(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<Vec2d> GetVec2(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<Vec3d> GetVec3(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<Vec4d> GetVec4(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<Quatd> GetQuat(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<LinearColor> GetColor(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<int32> GetInt(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<bool> GetBool(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<PlumeParticleId> GetId(PlumeChannelSlot slot, int32 index) const noexcept;
    Result<Vec3d> GetPosition(PlumeChannelSlot slot, int32 index) const noexcept;

    Result<double> GetFloat(StringView name, int32 index) noexcept;
    Result<Vec2d> GetVec2(StringView name, int32 index) noexcept;
    Result<Vec3d> GetVec3(StringView name, int32 index) noexcept;
    Result<Vec4d> GetVec4(StringView name, int32 index) noexcept;
    Result<Quatd> GetQuat(StringView name, int32 index) noexcept;
    Result<LinearColor> GetColor(StringView name, int32 index) noexcept;
    Result<int32> GetInt(StringView name, int32 index) noexcept;
    Result<bool> GetBool(StringView name, int32 index) noexcept;
    Result<PlumeParticleId> GetId(StringView name, int32 index) noexcept;
    Result<Vec3d> GetPosition(StringView name, int32 index) noexcept;

private:
    Result<const PlumeChannelStore*> Store() const noexcept;
    Result<void> Read(PlumeChannelSlot slot, int32 index, PlumeChannelValueKind kind,
                      void* values) const noexcept;
    Result<void> ReadNamed(StringView name, int32 index, PlumeChannelValueKind kind,
                           void* values) noexcept;

    Allocator* allocator_ = nullptr;
    PlumeChannelAccessTarget target_;
    bool previousFrame_ = false;
    Array<String> warned_;
    // 사본 reader의 원소다(있으면 target 대신 읽는다).
    Optional<PlumeChannelStore> snapshot_;
};

// 구독 콜백 인자다(12.14.7절 — UE FNDCSubscriptionInfo·OnNewElements). 번호는 그 소비 직후의 지금
// 프레임 game 묶음 기준이다. reader는 콜백 동안만 쓴다.
struct PlumeChannelUpdate {
    PlumeChannelReader* reader = nullptr;
    int32 first = 0;
    int32 last = 0;
    int32 count = 0;
};

// 구독 하나의 token이다(0은 빈 값).
struct PlumeChannelSubscription {
    uint64 token = 0;
};

} // namespace rocks
