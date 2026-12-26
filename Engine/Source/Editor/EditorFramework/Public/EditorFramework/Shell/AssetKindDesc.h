#pragma once

#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetPlacement.h>
#include <EditorFramework/Shell/AssetPreview.h>

#include <Core/Delegate.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::editor {

// 에셋 하나를 여는 함수다(편집기·레벨 열기). 실패 알림(대화상자·로그)은 여는 쪽이 한다.
using AssetOpener = Delegate<Result<void>(AssetId)>;
// 새 에셋 하나를 만드는 함수다(33.12절 5 — UE UFactory::FactoryCreateNew). 만든 에셋 id를
// 돌려준다. 실패 알림(대화상자·로그)은 만드는 쪽이 한다.
using AssetCreator = Delegate<Result<AssetId>(const AssetCreateArgs&)>;

// 에셋 종류 하나의 등록 내용이다(Docs/Design/RocksStrata/33-AssetKinds.ko.md STD146 — UE
// UAssetDefinition 대응).
//
// - type: 대표 에셋 타입(색인 항목 type). 파생 타입도 이 종류를 쓴다(조회는 부모 사슬 — STD147).
// - displayName: 사람이 보는 형식 이름(Loc — 예 "Static Mesh"). 비면 등록 InvalidArgument다.
// - icon·tint: 썸네일 없는 동안의 형식 그림과 색(에디터 그림 Content/Editor/Icons 아래 경로).
// - categories: AssetCategoryBit의 OR(0이면 Misc로 본다).
// - open: 여는 함수(없으면 묶지 않는다 — 열기는 대체 여는 쪽 몫, STD150).
// - create: 만드는 함수(있으면 Asset Browser Add 메뉴에 보인다 — 33.12절 5, 파생 타입에는 물려주지
//   않는다).
// - createMenu: 만들기 메뉴에서 범주 아래에 한 겹 더 두는 하위 메뉴의 이름이다(33.12절 9 — UE
//   FAssetCategoryPath의 하위 범주). 같은 이름끼리 모인다. 비면 범주에 바로 보인다.
// - createSection: 만들기 메뉴에서 제목 있는 묶음의 이름이다(33.12절 11 — UE
//   ECategoryMenuType::Section). 같은 이름끼리 제목 아래에 모이고, 제목 없는 종류 뒤, 하위 메뉴
//   앞에 온다. createMenu와 함께 쓰면 그 하위 메뉴 안의 묶음이다.
// - isAbstract: 이 타입 그대로인 에셋이 없는 묶음이다(파생 종류의 문맥 메뉴가 이 종류의 것을
//   물려받고, 섞어 고르면 이 종류의 메뉴가 열린다). Filters 메뉴에 보이지 않는다.
// - preview: 열지 않고 틀어 보는 방법(없어도 된다 — 파생 타입은 가장 가까운 종류의 것을 쓴다).
// - placement: 레벨 viewport에 끌어 놓을 때 만들 Actor(없어도 된다 — 파생 타입은 가장 가까운 종류의
//   것을 쓴다).
// - lease: 등록한 모듈의 코드 lease다(등록이 남은 동안 함수 코드를 보존한다 — 셸 자신은 비워도
//   된다).
//
// Text·Delegate를 쥐어 옮길 수만 있다.
struct AssetKindDesc {
    TypeId type{};
    Text displayName{};
    ui::VectorImageKey icon{};
    ui::ThemeSlot tint = ui::ThemeSlot::Foreground;
    uint32 categories = 0;
    AssetOpener open{};
    AssetCreator create{};
    Text createMenu{};
    Text createSection{};
    bool isAbstract = false;
    AssetPreview preview{};
    AssetPlacement placement{};
    ModuleLease lease{};
};

} // namespace rocks::editor
