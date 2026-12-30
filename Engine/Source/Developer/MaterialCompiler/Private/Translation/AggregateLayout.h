#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Text/StringView.h>
#include <MaterialCompiler/MaterialAggregateSnapshot.h>
#include <MaterialCompiler/MaterialIrType.h>
#include <MaterialSchema/MaterialAggregateAttributeType.h>

// 사용자 aggregate의 번역 배치다(Docs/Design/MaterialSystem 6.12절 개정 88). 번역이 snapshot에서
// 한 번 만들고(중첩은 먼저), aggregate 값(IR AggregateRef)의 기록은 배치 번호와 칸마다 IR 값이다.
namespace rocks::material::detail {

// 배치 없음 표지다(해석 실패·중첩이 아닌 칸).
inline constexpr uint32 NoAggregateLayout = NumericLimits<uint32>::Max();

// 중첩 aggregate 깊이 상한이다(순환이 아닌 사슬도 이보다 깊으면 V9 — 번역 재귀가 C++ 스택을
// 쓴다).
inline constexpr usize MaxMaterialAggregateNesting = 64;

// 칸 이름 둘이 같은가(Name과 같이 ASCII 대소문자만 무시하고 비ASCII는 byte로 본다 — UE FName,
// 노드 동적 핀 키가 Name이다).
inline bool SameAggregateSlotName(StringView first, StringView second) noexcept {
    if (first.ByteCount() != second.ByteCount()) {
        return false;
    }

    const auto fold = [](char value) noexcept {
        return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
    };
    for (usize index = 0; index < first.ByteCount(); ++index) {
        if (fold(first.Data()[index]) != fold(second.Data()[index])) {
            return false;
        }
    }

    return true;
}

// 칸 하나다. name은 snapshot 문자열이다(번역이 끝날 때까지 산다 — MaterialSourceProvider 수명).
struct AggregateSlot {
    StringView name;
    MaterialAggregateAttributeType type = MaterialAggregateAttributeType::Float4;
    // 칸 IR 형이다(Aggregate면 IrAggregateType).
    IrType irType;
    // type이 Aggregate면 중첩 배치 번호다.
    uint32 nested = NoAggregateLayout;
    float defaultValue[MaterialAggregateDefaultComponents] = {};
};

// aggregate 하나의 배치다. 칸은 번역기 칸 표의 [firstSlot, firstSlot + slotCount)다.
struct AggregateLayout {
    Guid asset;
    // 진단용 표시 이름이다(snapshot 문자열).
    StringView name;
    uint32 firstSlot = 0;
    uint32 slotCount = 0;
};

} // namespace rocks::material::detail
