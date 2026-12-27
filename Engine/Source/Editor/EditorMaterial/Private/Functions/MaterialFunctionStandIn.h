#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialStandIn.h"
#include "MaterialTemporaryAsset.h"

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;

} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;

// 함수 창이 번역하는 임시 머티리얼이다(Docs/Design/MaterialEditor 15.6절 "임시 머티리얼").
// 메모리에만 있다. 화면에 보이는 사본과 같은 함수로 채우므로 진단과 노드 그림이 화면과 같은
// 그래프를 본다.
//
// 사용 예:
//   auto material = standIn.Refresh();   // 번역하기 직전에 부른다
//   if (material) { (void)prepared.Prepare(gather, catalog, material.Value()); }
//
// 수명: Sources가 가리키는 것은 이 객체보다 오래 산다. 돌려준 객체는 이 객체가 부서질 때까지 살고,
// 다음 Refresh가 내용을 바꾸므로 그 전에 빌림을 놓는다. 소유 스레드 전용이다.
class MaterialFunctionStandIn final : public MaterialStandIn {
public:
    struct Sources {
        EditorPackageSet& packages;
        const MaterialCookCatalog& catalog;
        // MaterialFunction 객체와 그 에셋이다.
        ObjectHandle function{};
        AssetId asset{};
        // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판).
        AppliedAssetReader* applied = nullptr;
    };

    explicit MaterialFunctionStandIn(const Sources& sources) noexcept
        : sources_(sources), material_(sources.packages) {
    }

    ~MaterialFunctionStandIn() noexcept = default;

    MaterialFunctionStandIn(const MaterialFunctionStandIn&) = delete;
    MaterialFunctionStandIn& operator=(const MaterialFunctionStandIn&) = delete;

    // 함수의 지금 그래프로 머티리얼을 다시 채우고 그 객체를 준다. 오류: 앞에서 준 객체를 아직
    // 빌리고 있음 Busy, BuildFunctionPreviewMaterial의 오류, 할당 실패.
    Result<ObjectHandle> Refresh() noexcept override;

    ObjectHandle Function() const noexcept override {
        return sources_.function;
    }

    AssetId FunctionAsset() const noexcept override {
        return sources_.asset;
    }

private:
    Sources sources_;
    MaterialTemporaryAsset material_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
