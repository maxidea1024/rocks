#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

class PlumeChannel;

// 채널 변수 게임 저장의 성분 하나의 종류다(Docs/Design/Plume/12-GameplayIntegration/
// 12.14-Pu11b1ChannelCore.ko.md 12.14.5절 — UE ToDataChannelType).
enum class PlumeChannelComponent : uint8 {
    Double,
    Float,
    Int32,
};

// 채널 변수 하나의 게임 저장 배치다.
// - type: 자산의 Plume 타입(float은 double 저장이다).
// - components: 원소 하나의 성분(선언 순서, struct는 펼친 순서).
// - elementBytes: 원소 하나의 byte 수(성분 byte 합 — double 8, float·int32 4, 빈틈 없음).
// 수명: PlumeChannelLayout이 갖는다.
struct PlumeChannelLayoutVariable {
    explicit PlumeChannelLayoutVariable(Allocator& allocator) noexcept
        : name(allocator), components(allocator) {
    }

    String name;
    PlumeTypeId type;
    Array<PlumeChannelComponent> components;
    uint32 elementBytes = 0;
};

// 변수를 한 번 찾아 둔 자리다(UE FNDCVarWriter의 찾아 둔 변수 번호). 같은 layout에서만 뜻이 있다.
struct PlumeChannelSlot {
    uint32 variable = 0;
};

// 효과 채널 자산 하나의 게임 저장 배치다(12.14.5절). 만든 뒤 바뀌지 않고 SharedPtr<const>로 나눠
// 쓴다. 자료는 PlumeChannelStore가 갖는다.
//
// 사용 예:
//   auto layout = PlumeChannelLayout::Make(allocator, channel, asset, names);
//   if (!layout) { /* 잘못된 채널 — Error 로그가 남았다 */ }
//   auto slot = layout.Value()->Find("Position", PlumeTypes::Position);
//
// 스레드: 만든 뒤에는 읽기만 하므로 여러 스레드에서 읽을 수 있다.
class ROCKS_PLUME_API PlumeChannelLayout {
public:
    // channel(id asset)의 배치를 만든다. 이름·타입 원문은 names(자산을 읽은 registry의 pool)에서
    // 읽는다.
    //
    // 검사(어기면 CorruptData와 자산 id·변수·까닭을 담은 Error 로그): 빈 이름, 겹치는 이름(ASCII
    // 대소문자 무시), 모르는 타입 이름, 채널에 둘 수 없는 타입(half·halfVec2–4·matrix·객체·포트·
    // 그래프 전용 — 그런 성분을 가진 struct 포함, UE IsAllowedType).
    // 그 밖의 오류: 이름 읽기 실패(그 pool의 오류), 타입 등록 오류(PlumeTypeRegistry::Find),
    // OutOfMemory.
    static Result<SharedPtr<const PlumeChannelLayout>> Make(Allocator& allocator,
                                                            const PlumeChannel& channel,
                                                            AssetId asset,
                                                            NamePool& names) noexcept;

    AssetId Asset() const noexcept;
    Span<const PlumeChannelLayoutVariable> Variables() const noexcept;

    // 이름과 타입으로 찾는다(이름 비교는 ASCII 대소문자 무시). float과 double은 같은 저장이라 서로
    // 맞는다. 오류: 없는 이름 NotFound, 타입이 다르면 TypeMismatch.
    Result<PlumeChannelSlot> Find(StringView name, PlumeTypeId type) const noexcept;

    // 이름만으로 찾는다. 없으면 −1이다.
    int32 IndexOf(StringView name) const noexcept;

    // 이름·타입·성분 목록이 같은가(자산 새 판에서 자료를 둘지 가른다 — 12.14.8절).
    bool SameShape(const PlumeChannelLayout& other) const noexcept;

    explicit PlumeChannelLayout(Allocator& allocator) noexcept;

private:
    AssetId asset_;
    Array<PlumeChannelLayoutVariable> variables_;
};

// 타입의 게임 저장 성분을 components 끝에 붙인다(12.14.5절 표). 채널에 둘 수 없는 타입이면
// InvalidArgument, 등록되지 않은 번호면 NotFound, 할당 실패 OutOfMemory다. 실패하면 components를
// 바꾸지 않는다.
ROCKS_PLUME_API Result<void> PlumeChannelAppendComponents(Array<PlumeChannelComponent>& components,
                                                          PlumeTypeId type) noexcept;

// 성분 하나의 byte 수다(double 8, 그 밖 4).
constexpr uint32 PlumeChannelComponentBytes(PlumeChannelComponent component) noexcept {
    return component == PlumeChannelComponent::Double ? 8u : 4u;
}

} // namespace rocks
