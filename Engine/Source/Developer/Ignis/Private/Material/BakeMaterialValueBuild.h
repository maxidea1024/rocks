#pragma once

#include "BakeMaterialValueStatus.h"
#include "BakeMaterialValues.h"

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

class MaterialCookCatalog;
class MaterialTranslationPrepared;
class ObjectRegistry;

namespace material {

class IrModule;

} // namespace material

} // namespace rocks

// 조합 값 만들기다(Docs/Design/Ignis 14.9.3절 IG4a3b, 결정 IGD54·IGD55). 에디터 패키지에는 쿠킹
// 표가 없으므로 쿠킹과 같은 클래스(MaterialTranslationLinker)로 표와 연결을 만들고, 런타임과 같은
// 함수(ApplyMaterialInstanceOverrides)로 인스턴스 사슬 override를 덮는다.
namespace rocks::bake_material {

// 입력이다(모두 빌린다). prepared는 representative로 Prepare한 상태이고, module은 그 입력(또는
// variantHash가 같은 조합의 입력)으로 번역한 모듈이다.
struct BakeMaterialValueInputs {
    ObjectRegistry* registry = nullptr;
    ObjectAccessContext access{};
    const MaterialCookCatalog* catalog = nullptr;
    const MaterialTranslationPrepared* prepared = nullptr;
    const material::IrModule* module = nullptr;
    // 조합의 대표 객체(Material 또는 MaterialInstance)와 그 에셋 id(Log용)다.
    ObjectHandle representative{};
    AssetId asset{};
};

// out을 비우고 채운다. Ready가 아니면 out은 쓰지 않는다. 오류: 할당 실패(OutOfMemory)만이다.
// 스레드: 에디터 Registry 소유 스레드 전용이다(prepared의 읽기 borrow를 쥔 동안).
//
// 사용 예:
//   BakeMaterialValues values(allocator);
//   auto status = BuildBakeMaterialValues(allocator, inputs, values);
//   if (!status) { return ... }
//   if (status.Value() != BakeMaterialValueStatus::Ready) { ... IGN033 ... }
Result<BakeMaterialValueStatus> BuildBakeMaterialValues(Allocator& allocator,
                                                        const BakeMaterialValueInputs& inputs,
                                                        BakeMaterialValues& out) noexcept;

} // namespace rocks::bake_material
