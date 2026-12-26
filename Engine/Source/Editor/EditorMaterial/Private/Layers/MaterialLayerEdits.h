#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MaterialCook/MaterialInstanceParameterWrite.h>
#include <MaterialCook/MaterialLayerStackView.h>

namespace rocks::editor {

// 레이어의 함수 자리다.
enum class MaterialLayerSlot : uint8 {
    Layer,
    Blend,
};

// 레이어 스택을 고치는 함수들이다(Docs/Design/MaterialEditor 15.8절 — UE FMaterialLayersFunctions의
// 편집 함수). 에셋과 기록을 모른다. 부른 쪽이 고친 스택을 인스턴스나 머티리얼 노드에 쓴다.
//
// 번호 0은 배경 레이어다. 배경은 지우거나 옮기거나 숨기거나 이름을 바꿀 수 없고 혼합도 없다. 할 수
// 없는 일과 바뀔 것이 없는 일은 거짓이고 스택은 그대로다.
//
// 사용 예(맨 위에 레이어를 더하고 함수를 정한다):
//   if (auto added = AddMaterialLayer(stack, layerId); !added) { return added; }
//   (void)SetMaterialLayerFunction(stack, stack.layers.Size() - 1, MaterialLayerSlot::Layer, rust);

// 배경 레이어의 id다(UE BackgroundGuid). 모든 머티리얼이 같다.
inline constexpr Guid MaterialBackgroundLayerId{0x0000000200000000ull, 0};

// 맨 위에 빈 레이어 "Layer N"을 더한다. 스택이 비었으면 배경부터 만든다. 오류: 할당 실패.
Result<void> AddMaterialLayer(MaterialLayerStackView& stack, Guid layerId) noexcept;

// 이름이 "Background"인 배경 레이어를 더한다(빈 스택에만). 오류: 할당 실패.
Result<void> AddMaterialBackgroundLayer(MaterialLayerStackView& stack) noexcept;

// 레이어를 지운다. 부모에서 온 것이면 지운 부모 레이어로 적어, 다시 끼워지지 않게 한다. 오류: 할당
// 실패.
Result<bool> RemoveMaterialLayer(MaterialLayerStackView& stack, usize index) noexcept;

// from 레이어를 gap 자리에 끼운다. gap은 옮기기 전 번호로 센 틈이다: gap 레이어 바로 아래이고,
// Size()면 맨 위다. 배경 아래(0)는 안 된다. 오류: 할당 실패.
Result<bool> MoveMaterialLayer(MaterialLayerStackView& stack, usize from, usize gap) noexcept;

bool SetMaterialLayerVisible(MaterialLayerStackView& stack, usize index, bool isVisible) noexcept;

// 그 레이어와 배경만 보인다. 이미 그렇게 보이면 모두 보인다.
bool IsolateMaterialLayer(MaterialLayerStackView& stack, usize index) noexcept;

// 이름을 바꾸고 부모와 끊는다. 빈 이름은 받지 않는다. 오류: 할당 실패.
Result<bool> RenameMaterialLayer(MaterialLayerStackView& stack, usize index,
                                 StringView name) noexcept;

// 자리의 함수를 바꾸고 부모와 끊는다(null이면 비운다).
bool SetMaterialLayerFunction(MaterialLayerStackView& stack, usize index, MaterialLayerSlot slot,
                              Guid function) noexcept;

bool SetMaterialLayerRestricted(MaterialLayerStackView& stack, usize index, MaterialLayerSlot slot,
                                bool isRestricted) noexcept;

// 부모와 이어진 레이어를 끊는다. 값은 그대로다.
bool UnlinkMaterialLayer(MaterialLayerStackView& stack, usize index) noexcept;

// 끊긴 레이어를 모두 잇고 지운 부모 레이어를 돌려놓는다. parent는 부모의 유효 스택이다. 오류:
// ResolveMaterialLayers의 오류(그때 stack은 일부만 바뀐 상태다).
Result<bool> RelinkMaterialLayers(MaterialLayerStackView& stack,
                                  const MaterialLayerStackView& parent) noexcept;

// 끊긴 레이어나 지운 부모 레이어가 있는가다.
bool HasUnlinkedMaterialLayers(const MaterialLayerStackView& stack) noexcept;

// stack이 부모의 스택 그대로인가다. 그러면 인스턴스가 덮을 까닭이 없다.
bool MatchesParentLayers(const MaterialLayerStackView& stack,
                         const MaterialLayerStackView& parent) noexcept;

// after에 없거나 함수가 바뀐 before의 자리를 out 뒤에 붙인다. 그 자리의 파라미터는 이제 다른 함수의
// 것이다. 오류: 할당 실패.
Result<void> CollectChangedLayerScopes(const MaterialLayerStackView& before,
                                       const MaterialLayerStackView& after,
                                       Array<MaterialLayerScope>& out) noexcept;

// 자리의 함수다. 배경의 혼합과 없는 번호는 null이다.
Guid MaterialLayerFunctionAt(const MaterialLayerStackView& stack, usize index,
                             MaterialLayerSlot slot) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
