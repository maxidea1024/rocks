#pragma once

#include <EditorFramework/Shell/AssetKindDesc.h>

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetBrowsing;

// 만들기 메뉴를 누른 자리다(AssetCreationDesc::begin이 받는다). 부르는 동안만 유효하다.
struct AssetCreationStart {
    // 메뉴를 누른 Asset Browser다. 이것이 붙은 창 위에 물음을 띄운다.
    const ui::Element& owner;
    // 그 Asset Browser의 셸 연결이다. 에셋을 고르는 창을 띄우고, 고른 뒤 BeginCreate를 부른다.
    // 셸이 끝날 때까지 산다.
    ShellAssetBrowsing& browsing;
    // 만들 폴더의 논리 경로다("/Game/Characters").
    StringView folder{};
};

// 이름을 짓기 전에 물을 것이 있는 에셋의 시작 함수다. 실패 알림은 받은 쪽이 한다.
using AssetCreationStarter = Delegate<void(const AssetCreationStart&)>;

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
//
// 스켈레톤처럼 먼저 골라야 만들 수 있으면 create 대신 begin을 준다. 고른 뒤
// ShellAssetBrowsing::BeginCreate로 이름 짓기를 시작한다(UE UFactory::ConfigureProperties):
//   .begin = AssetCreationStarter::CreateLambda([this](const AssetCreationStart& start) noexcept {
//       PickSkeleton(start);
//   })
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
    // create와 begin은 하나만 준다.
    AssetCreator create{};
    AssetCreationStarter begin{};
    // AssetKindDesc::createSection과 같다.
    Text createSection{};
    ModuleLease lease{};
};

} // namespace rocks::editor
