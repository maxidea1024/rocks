#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <World/Debug/DebugDrawSource.h>
#include <World/Debug/LineBatcher.h>

namespace rocks {

class LineBatchSubsystem;
struct DebugDrawView;

// World 하나의 Plume 디버그 선 공급자다(Docs/Design/Plume/09-DataPorts/
// 09.19-Pu8g2DebugDrawPort.ko.md 9.19.8절 — PUD336). PlumeWorldSubsystem이 하나 가진다.
// DebugDrawPort 인스턴스가 마지막 뒤 tick 선(World 좌표)을 쥐고, 이 공급자가 packet마다 등록
// 차례로 그 선을 넣는다. 그래서 선은 다음 뒤 tick까지 남는다(일시정지 중에도).
//
// 사용 예(DebugDrawPort 뒤 tick):
//   if (auto added = source->Register(*lineBatch, state.submitted); !added) { ... }
//   source->Unregister(state.submitted); // DestroyInstance
//
// 스레드: World의 게임 스레드에서만 쓴다(Plume 뒤 tick과 packet 만들기는 겹치지 않는다).
class ROCKS_ENGINEPLUME_API PlumeDebugLineSource final : public DebugDrawSource {
public:
    explicit PlumeDebugLineSource(Allocator& allocator) noexcept;

    // lines를 등록한다. 첫 등록이면 lineBatch에 이 공급자를 붙인다(AddSource). lines는
    // Unregister까지 살아 있어야 한다. 이미 등록한 lines면 아무것도 하지 않는다.
    // 오류: 목록 할당·붙이기 실패(OutOfMemory 등 — AddSource 오류 그대로, 등록하지 않는다).
    Result<void> Register(LineBatchSubsystem& lineBatch, const Array<BatchedLine>& lines) noexcept;
    // lines를 뺀다(없으면 아무것도 하지 않는다). 공급자는 붙은 채 둔다.
    void Unregister(const Array<BatchedLine>& lines) noexcept;
    // 붙은 LineBatchSubsystem에서 뗀다(PlumeWorldSubsystem 정리). lineBatch가 null이면(이미 정리된
    // subsystem — 공급자 목록도 함께 없어짐) 떼지 않고 붙음 표시만 지운다.
    void Detach(LineBatchSubsystem* lineBatch) noexcept;
    // 등록한 선 목록 수다(시험용).
    usize EntryCount() const noexcept {
        return entries_.Size();
    }

    // 등록 차례로 각 목록의 선을 out에 넣는다.
    void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override;

private:
    Array<const Array<BatchedLine>*> entries_;
    LineBatchSubsystem* attached_ = nullptr;
};

} // namespace rocks
