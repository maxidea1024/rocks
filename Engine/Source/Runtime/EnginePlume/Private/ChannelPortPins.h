#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelStore.h>
#include <Plume/PlumeCompiledVariadicPin.h>
#include <PlumeVm/PlumeVmExternal.h>

namespace rocks {

// 채널 포트 가변 핀 성분 하나의 VM 값 종류다.
// - Float: float 성분(채널 double·float).
// - Position: position 축 하나(채널 double — 효과 좌표 + tile 원점).
// - Int: int 성분(채널 int32).
// - Bool: VM bool(−1·0)과 채널 bool(1·0).
enum class ChannelPinValue : uint8 {
    Float,
    Position,
    Int,
    Bool,
};

// 가변 핀 성분 하나의 자리다.
// - vmSlot: 함수 입력·출력의 성분 번호(고정 인자 성분 뒤 — 절대 번호).
// - byteOffset: 채널 원소 안 byte 위치.
// - axis: Position 성분의 축(0–2).
struct ChannelPinComponent {
    uint32 vmSlot = 0;
    uint32 byteOffset = 0;
    uint8 axis = 0;
    PlumeChannelComponent stored = PlumeChannelComponent::Double;
    ChannelPinValue value = ChannelPinValue::Float;
};

// 가변 핀 하나다. valid가 거짓이면 채널에 없는 변수·다른 타입이라 성분을 건너뛴다(값 0·Success
// 거짓 — Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.5절).
struct ChannelPinBinding {
    PlumeChannelSlot slot;
    bool valid = false;
    uint32 first = 0;
    uint32 count = 0;
};

// 채널 포트 함수 하나의 가변 핀을 채널 변수에 맞춘 표다(결합 때 한 번 만들고 VM 함수가 읽는다 —
// 12.15.5·12.15.6절). 핀 성분의 VM 차례는 핀마다 float 성분 → int 성분 → half 성분이고(번역기
// ComponentTypes), 채널 원소 성분은 선언 차례다(12.14.5절). 같은 타입 안에서 종류마다 선언
// 차례라 둘을 맞출 수 있다.
//
// 사용 예(Bind 안):
//   ChannelPortPins pins(allocator);
//   auto slots = pins.Build(layout, info.variadicInputs, 2, missing);
//   if (!slots || 2 + slots.Value() != info.inputCount) { /* NotFound */ }
//
// 수명: 결합한 인스턴스 데이터가 갖는다. 스레드: 만든 뒤 읽기만 한다.
class ChannelPortPins {
public:
    explicit ChannelPortPins(Allocator& allocator) noexcept;

    ChannelPortPins(ChannelPortPins&&) noexcept = default;
    ChannelPortPins& operator=(ChannelPortPins&&) noexcept = default;
    ChannelPortPins(const ChannelPortPins&) = delete;
    ChannelPortPins& operator=(const ChannelPortPins&) = delete;

    // pins를 layout(null이면 모두 맞지 않음)의 변수에 맞춘다. firstSlot은 첫 가변 성분의 VM
    // 번호다. 돌려주는 값은 가변 성분 VM 수다. 맞지 않는 핀 이름은 missing에 ", "로 붙인다.
    // 오류: 핀 타입이 등록되지 않았거나 데이터셋 타입이 아니면 NotFound, 할당 실패 OutOfMemory.
    Result<uint32> Build(const PlumeChannelLayout* layout,
                         Span<const PlumeCompiledVariadicPin> pins, uint32 firstSlot,
                         String& missing) noexcept;

    // 모든 핀이 채널에 맞는가(핀이 없으면 참).
    bool AllValid() const noexcept {
        return allValid_;
    }

    // 행 row의 가변 입력을 store 원소 index에 쓴다(맞는 핀만). origin은 효과 좌표의 World 원점
    // (tile × 크기)이다. 전제: index < store.Count(), store layout이 Build의 layout이다.
    void WriteRow(const PlumeVmExternalContext& context, int32 row, PlumeChannelStore& store,
                  usize index, const Vec3d& origin) const noexcept;

    // store 원소 index(store가 null이면 0)를 행 row의 가변 출력에 쓴다. 맞지 않는 핀은 0이다.
    void ReadRow(const PlumeVmExternalContext& context, int32 row, const PlumeChannelStore* store,
                 usize index, const Vec3d& origin) const noexcept;

    // 가변 출력을 모두 0으로 쓴다.
    void ZeroRow(const PlumeVmExternalContext& context, int32 row) const noexcept;

    // 행 row의 가변 입력 성분을 모두 store 원소 index의 같은 성분과 op(PlumeConditionalOperator
    // 값)로 맞춰 본다([입력] [op] [채널 값] — UE SpawnConditional EvalConditional,
    // Docs/Design/Plume/ 12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 모두
    // 맞으면 참이다. 핀이 없으면 참, 맞지 않는 핀(없는 변수·다른 타입)이 하나라도 있으면 거짓이다.
    // position 성분은 효과 좌표(채널 값 − origin)로 맞춘다. bool은 참·거짓으로 맞춘다. 모르는 op는
    // 거짓이다. 전제: index < store.Count(), store layout이 Build의 layout이다.
    bool MatchRow(const PlumeVmExternalContext& context, int32 row, const PlumeChannelStore& store,
                  usize index, const Vec3d& origin, int32 op) const noexcept;

    // store 원소 index의 맞는 핀 성분을 핀·성분 차례로 double로 out에 쓰고 쓴 수를 돌려준다(out이
    // 모자라면 거기까지). position 성분은 효과 좌표(− origin), bool은 1·0이다. 생성 함수의
    // specifier 변수 읽기에 쓴다(12.15.7절). 전제: index < store.Count(), store layout이 Build의
    // layout이다.
    usize ReadComponents(const PlumeChannelStore& store, usize index, const Vec3d& origin,
                         Span<double> out) const noexcept;

private:
    Array<ChannelPinBinding> pins_;
    Array<ChannelPinComponent> components_;
    // 맞지 않는 핀까지 모든 가변 성분의 VM 번호와 종류다(ZeroRow).
    Array<uint32> floatSlots_;
    Array<uint32> intSlots_;
    bool allValid_ = true;
};

// 가변 핀 목록의 결합 열쇠다(이름과 타입을 차례로 잇는다 — 같은 결합을 다시 쓸 때 맞춘다).
// 오류: 할당 실패.
Result<void> ChannelPinKey(Span<const PlumeCompiledVariadicPin> pins, String& out) noexcept;

} // namespace rocks
