#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerEdits.h"

#include <Core/Result.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 함수 인스턴스 사슬의 끝에 있는 함수다.
struct MaterialFunctionRoot {
    AssetId function{};
    material::MaterialFunctionUsage usage = material::MaterialFunctionUsage::General;
};

// function(함수나 함수 인스턴스)의 뿌리다. 닫힌 에셋은 색인의 태그로, 열린 에셋은 지금 객체로
// 읽는다. 고르는 목록이 에셋마다 부르므로 태그가 있는 파일은 열지 않는다. 오류: 사슬에 색인에
// 없는 에셋이나 부모 없는 인스턴스가 있음 NotFound, 함수가 아님 TypeMismatch, 사슬이 돌면
// CycleDetected, 에셋을 열지 못함.
Result<MaterialFunctionRoot> FindMaterialFunctionRoot(EditorPackageSet& packages,
                                                      const AssetIndex& index,
                                                      AssetId function) noexcept;

// candidate를 레이어의 slot 자리에 고를 수 있는가다(Docs/Design/MaterialEditor 15.8절 — UE
// SMaterialLayersFunctionsInstanceTree::FilterLayerAssets). 레이어 자리는 레이어와 일반 함수,
// 혼합 자리는 혼합만 받는다. related가 null이 아니면 뿌리가 related인 것만 받는다. 뿌리를 읽지
// 못하면 거짓이다.
//
// 사용 예(지금 함수의 친척만):
//   auto root = FindMaterialFunctionRoot(packages, index, current);
//   ... CanPickMaterialLayerFunction(packages, index, MaterialLayerSlot::Layer,
//                                    root ? root.Value().function : AssetId{}, candidate)
bool CanPickMaterialLayerFunction(EditorPackageSet& packages, const AssetIndex& index,
                                  MaterialLayerSlot slot, AssetId related,
                                  AssetId candidate) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
