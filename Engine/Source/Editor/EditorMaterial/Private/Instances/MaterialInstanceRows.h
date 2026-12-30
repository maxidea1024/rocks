#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceRow.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;

} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;

// 인스턴스 하나의 줄 전체다.
struct MaterialInstanceRows {
    explicit MaterialInstanceRows(Allocator& allocator) noexcept
        : rows(allocator), assets(allocator) {
    }

    // 파라미터(ListMaterialInstanceParameters의 순서), 사용 대상, 사용자 scene texture 순이다. 칸이
    // 없는 파라미터도 있다.
    Array<MaterialInstanceRow> rows;
    // 줄을 정한 다른 에셋이다. 하나라도 바뀌면 다시 만든다.
    Array<AssetId> assets;
    // 어느 파라미터도 가리키지 않는 override의 수다.
    usize unknownOverrides = 0;
    // 그래프가 profile을 쓴다(MaterialInstanceGraphFacts).
    bool usesSubsurfaceProfile = false;
    bool usesSpecularProfile = false;
    bool usesToonProfile = false;
};

// instance의 줄을 만들고 값을 읽는다(Docs/Design/MaterialEditor 15.5절). 부모가 없으면 줄이 없다.
// applied가 있으면 다른 창이 적용하지 않은 머티리얼과 함수를 적용한 판으로 읽는다.
//
// function은 instance가 대신하는 함수 인스턴스다(15.7절 — MaterialFunctionInstanceStandIn). 있으면
// 파라미터 줄만 만들고, 덮은 값과 갈 곳 없는 override는 그 객체에서 읽는다. 함수 인스턴스가 덮을 수
// 없는 종류(DynamicBool)는 칸이 없다.
//
// 사용 예:
//   MaterialInstanceRows rows(allocator);
//   if (auto listed = ListMaterialInstanceRows(packages, catalog, instance, rows); !listed) { ... }
//
// 스레드: 에셋 Registry의 소유 스레드 전용이다. 오류: ListMaterialInstanceParameters의 오류, 부모를
// 읽지 못함, 할당 실패. 실패하면 rows는 비고 assets는 그때까지 읽은 것이다(고치면 다시 만들 수
// 있게).
Result<void> ListMaterialInstanceRows(EditorPackageSet& packages,
                                      const MaterialCookCatalog& catalog, ObjectHandle instance,
                                      MaterialInstanceRows& out,
                                      AppliedAssetReader* applied = nullptr,
                                      ObjectHandle function = {}) noexcept;

// rows의 own과 inherited를 다시 읽는다(function은 위와 같다). 오류: 부모를 읽지 못함, 할당 실패.
// 실패하면 rows는 일부만 새 값이다.
Result<void> ReadMaterialInstanceRowValues(EditorPackageSet& packages, ObjectHandle instance,
                                           Span<MaterialInstanceRow> rows,
                                           AppliedAssetReader* applied = nullptr,
                                           ObjectHandle function = {}) noexcept;

// row의 값을 담는 필드의 이름이다(편집 명령에 줄 필드). 파라미터의 필드는 함수 인스턴스도 같다.
StringView MaterialInstanceRowField(const MaterialInstanceRow& row) noexcept;

// type 파라미터의 value가 가리키는 에셋을 연다. 인스턴스가 객체로 참조하는 종류만 열고, 나머지는
// null이다. 오류: 에셋을 열지 못함.
Result<ObjectHandle> OpenMaterialParameterAsset(EditorPackageSet& packages,
                                                material::MaterialParameterType type,
                                                const MaterialParameterValue& value) noexcept;

// value가 가리키는 에셋을 연다. 인스턴스가 객체로 참조하는 종류만 열고, 나머지는 null이다.
Result<ObjectHandle> OpenMaterialInstanceRowAsset(EditorPackageSet& packages,
                                                  const MaterialInstanceRow& row,
                                                  const MaterialInstanceRowValue& value) noexcept;

// value를 instance(파라미터면 함수 인스턴스도 된다)에 쓴다. asset은 OpenMaterialInstanceRowAsset의
// 결과다. 바뀐 것이 있으면 참이다. 기록과 통지는 하지 않는다(편집 명령 안에서 부른다). 오류:
// SetMaterialParameterOverride의 오류, 할당 실패.
Result<bool> WriteMaterialInstanceRow(EditorPackageSet& packages, ObjectHandle instance,
                                      const MaterialInstanceRow& row,
                                      const MaterialInstanceRowValue& value,
                                      ObjectHandle asset) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
