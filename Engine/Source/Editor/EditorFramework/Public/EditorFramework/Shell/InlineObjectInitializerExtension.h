#pragma once

#include <Core/Lifetime/ModuleLease.h>
#include <EditorBackend/InlineObjects/InlineObjectInitializer.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// 새 안쪽 객체의 값을 고치는 함수 하나의 등록이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md
// IO-D10). 편집기 모듈이 Startup에서 건다. type의 파생에도 듣는다. lease는 등록한 모듈의 코드
// lease다.
//
// 사용 예(겹치지 않는 번호가 있어야 하는 타입):
//   auto token = shell->Extensions().RegisterInlineObjectInitializer(
//       {.type = ObjectTypeIdOf<SmartObjectSlot>(),
//        .initializer = InlineObjectInitializer::CreateStatic(&GiveSlotNewId),
//        .lease = context.Lease()});
struct InlineObjectInitializerExtension {
    TypeId type{};
    InlineObjectInitializer initializer{};
    ModuleLease lease{};
};

} // namespace rocks::editor
