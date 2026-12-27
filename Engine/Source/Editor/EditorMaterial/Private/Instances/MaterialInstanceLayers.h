#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialCook/MaterialLayerChoices.h>
#include <MaterialCook/MaterialLayerStackView.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class EditorPackageSet;
} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;

// 인스턴스 하나의 레이어 스택이다(Docs/Design/MaterialEditor 15.8절).
struct MaterialInstanceLayers {
    explicit MaterialInstanceLayers(Allocator& allocator) noexcept
        : own(allocator), parent(allocator), choices(allocator) {
    }

    // 인스턴스의 유효 스택과 부모의 유효 스택이다.
    MaterialLayerStackView own;
    MaterialLayerStackView parent;
    // 루트 머티리얼의 레이어 노드가 고르게 하는 함수다.
    MaterialLayerChoices choices;
    // 루트 머티리얼에 레이어 노드가 있다. 거짓이면 두 스택은 비었다.
    bool hasStack = false;
    // 인스턴스가 스택을 덮는다. 읽지 못한 스택이어도 맞는 값이다.
    bool isOverridden = false;
    // 스택을 읽지 못한 원인이다. 그때는 부모로 되돌리는 것만 할 수 있다.
    ErrorCode error = ErrorCode::None;
};

// 두 값이 화면에 같게 보이는가다.
bool SameMaterialInstanceLayers(const MaterialInstanceLayers& left,
                                const MaterialInstanceLayers& right) noexcept;

// instance(MaterialInstance)의 스택을 out에 읽는다(앞의 내용은 지운다). 부모가 없으면 스택도 없다.
// 깨진 스택은 out.error로 알린다. applied가 있으면 다른 창이 적용하지 않은 부모를 적용한 판으로
// 읽는다.
//
// 스레드: 에셋 Registry의 소유 스레드 전용이다. 오류: 다른 쪽이 에셋을 잡고 있음 Busy, 할당 실패.
Result<void> ReadMaterialInstanceLayers(EditorPackageSet& packages, ObjectHandle instance,
                                        MaterialInstanceLayers& out,
                                        AppliedAssetReader* applied = nullptr) noexcept;

// stack의 함수 에셋을 연다. out은 레이어마다 레이어 함수와 혼합 함수 둘씩이다(null 자리는 null).
// 부모와 이어진 레이어의 함수는 부모에서 다시 읽으므로 열지 못해도 null로 둔다. 오류: 자기 레이어의
// 함수를 열지 못함, 할당 실패.
Result<void> OpenMaterialLayerAssets(EditorPackageSet& packages,
                                     const MaterialLayerStackView& stack,
                                     Array<ObjectHandle>& out) noexcept;

// stack으로 instance의 스택을 덮는다. assets는 OpenMaterialLayerAssets의 결과다. 기록과 통지는 하지
// 않는다(편집 명령 안에서 부른다). 오류: assets의 수가 맞지 않음 InvalidArgument, 참조 변경 오류,
// 할당 실패.
Result<bool> WriteMaterialInstanceLayers(EditorPackageSet& packages, ObjectHandle instance,
                                         const MaterialLayerStackView& stack,
                                         Span<const ObjectHandle> assets) noexcept;

// instance가 덮은 스택을 버린다. 덮지 않았고 남은 값도 없으면 거짓이다. 나머지는 위와 같다.
Result<bool> ClearMaterialInstanceLayers(EditorPackageSet& packages,
                                         ObjectHandle instance) noexcept;

// 위의 둘이 고치는 필드다(편집 명령에 준다).
Span<const StringView> MaterialInstanceLayerFields() noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
