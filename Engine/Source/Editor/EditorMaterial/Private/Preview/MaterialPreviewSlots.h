#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
class World;

} // namespace rocks

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialPreview;

// 미리보기 메시의 머티리얼 슬롯 하나다.
struct MaterialPreviewSlot {
    explicit MaterialPreviewSlot(Allocator& allocator) noexcept : name(allocator) {
    }

    // 슬롯 이름이다(이름이 없으면 비었다).
    String name;
    // 메시가 그 슬롯에 정한 머티리얼이다. 정하지 않았으면 엔진 기본 머티리얼이고, 읽지 못했으면
    // null이다(까닭은 로그).
    AssetId material{};
};

// component(정적 메시나 스킨 메시 컴포넌트)가 보이는 메시의 슬롯을 순서대로 읽는다. 아직 로드하지
// 않았으면 비었다. 오류: 할당 실패, 메시 객체를 읽지 못함.
//
// 사용 예:
//   Array<MaterialPreviewSlot> slots(allocator);
//   if (ReadMaterialPreviewSlots(scene.GetWorld(), component, slots)) { ... slots[0].name ... }
Result<void> ReadMaterialPreviewSlots(World& world, ObjectHandle component,
                                      Array<MaterialPreviewSlot>& out) noexcept;

// registry의 메시 객체(StaticMesh나 SkeletalMesh)의 슬롯을 out 끝에 더한다. 위 함수가 로드한 메시에
// 쓴다. 오류: 할당 실패, 객체를 읽지 못함, 메시가 아님 TypeMismatch.
Result<void> ReadMeshMaterialSlots(ObjectRegistry& registry, ObjectHandle mesh,
                                   Array<MaterialPreviewSlot>& out) noexcept;

// 슬롯 메뉴를 채운다(Docs/Design/MaterialEditor 12.5절 MED35): 모두 켜기, 모두 끄기, 슬롯마다 그
// 슬롯의 원래 머티리얼 그림과 체크 상자. 고른 뒤에도 메뉴가 열려 있다. slots는 preview->ReadSlots의
// 결과다. 오류: 요소 만들기 실패.
Result<void> FillMaterialPreviewSlotMenu(ui::MenuBuilder& menu, Allocator& allocator,
                                         const SharedPtr<MaterialPreview>& preview,
                                         Span<const MaterialPreviewSlot> slots) noexcept;

} // namespace rocks::editor
