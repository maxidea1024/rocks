#pragma once

#include <EditorFramework/Shell/AssetKindDesc.h>

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 이미 등록된 종류를 다른 처음 내용으로 만드는 방법이다(Docs/Design/RocksStrata 33.12절 11 — UE는
// 클래스마다 UFactory를 둔다). 머티리얼 레이어처럼 타입은 같고 처음 내용만 다른 에셋을 만들기
// 메뉴에 따로 보인다. 종류 자신의 만드는 방법은 AssetKindDesc::create다.
//
// 사용 예:
//   auto token = kinds.RegisterCreation(
//       {.type = ObjectTypeIdOf<MaterialFunction>(),
//        .displayName = Text(Loc("AssetKind.MaterialLayer", "Material Layer")),
//        .defaultName = "NewMaterialLayer",
//        .icon = ui::VectorImageKey::FromPath("AssetBrowser/Material"),
//        .categories = AssetCategoryBit(AssetCategory::Material),
//        .create = AssetCreator::CreateLambda(...)});
struct AssetCreationDesc {
    // 만들 에셋의 타입이다. 종류가 등록되어 있지 않아도 된다(등록 순서를 따지지 않는다).
    TypeId type{};
    // 메뉴에 보이는 이름이다.
    Text displayName{};
    // 이름을 지을 때 처음 보이는 이름이다. 문자열은 등록이 남은 동안 산다(보통 리터럴).
    StringView defaultName{};
    ui::VectorImageKey icon{};
    // AssetCategoryBit의 OR다(0이면 Misc로 본다).
    uint32 categories = 0;
    AssetCreator create{};
    // AssetKindDesc::createSection과 같다.
    Text createSection{};
    ModuleLease lease{};
};

} // namespace rocks::editor
