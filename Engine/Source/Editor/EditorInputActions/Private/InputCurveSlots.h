#pragma once

#include "CurveSlotPlan.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <InputActions/Haptics/HapticEffect.h>
#include <InputActions/InputActionSettings.h>
#include <InputActions/InputBinding.h>
#include <InputActions/InputContextData.h>

// 입력 데이터에 적힌 커브 에셋 slot을 모으고 옮긴다(Docs/Design/InputActions 2.9·9.6절). slot은
// 모디파이어의 응답 커브 셋과 진동 채널의 커브다. 모디파이어의 종류가 응답 커브가 아니어도 적힌
// slot은 쓰는 것으로 본다(종류를 되돌리면 고른 커브가 그대로 나온다 — 다른 매개변수와 같다).
namespace rocks::editor {

// slot을 데이터 순서로 slots 뒤에 붙인다(NoCurveAssetSlot은 뺀다). 오류: 할당 실패 OutOfMemory.
Result<void> TryCollectCurveSlots(const input::InputActionSettings& settings,
                                  Array<uint32>& slots) noexcept;
// 기본 바인딩과 프로필 바인딩을 모두 본다.
Result<void> TryCollectCurveSlots(const input::InputContextData& data,
                                  Array<uint32>& slots) noexcept;
Result<void> TryCollectCurveSlots(const input::HapticEffect& effect, Array<uint32>& slots) noexcept;
Result<void> TryCollectCurveSlots(Span<const input::InputBinding> bindings,
                                  Array<uint32>& slots) noexcept;

// 크기가 count이던 목록에서 removed번 원소가 빠졌을 때 그 뒤를 가리키던 slot을 하나 당긴다. 목록
// 밖을 가리키던 slot은 그대로다(깨진 데이터를 감추지 않는다 — 모으기가 거부한다).
void PullCurveSlots(input::InputActionSettings& settings, uint32 removed, usize count) noexcept;
void PullCurveSlots(input::InputContextData& data, uint32 removed, usize count) noexcept;
void PullCurveSlots(input::HapticEffect& effect, uint32 removed, usize count) noexcept;

// number를 가리키는 slot을 모두 NoCurveAssetSlot으로 바꾸고 그 수를 돌려준다.
usize ClearCurveSlots(input::InputActionSettings& settings, uint32 number) noexcept;
usize ClearCurveSlots(input::InputContextData& data, uint32 number) noexcept;
usize ClearCurveSlots(input::HapticEffect& effect, uint32 number) noexcept;

// 매핑에 적힌 slot을 모두 moved[slot]으로 바꾼다. moved 밖의 slot은 NoCurveAssetSlot이 된다.
void ReplaceCurveSlots(Span<input::InputBinding> bindings, Span<const uint32> moved) noexcept;

} // namespace rocks::editor
