#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 에셋을 고르는 핀 값 칸의 재료다(Docs/Design/NodeGraph 11.4.7절). 캔버스는 에셋 세션을 모르므로
// 호스트가 GraphCanvas::SetAssetFieldFactory로 준 공장이 칸을 만든다. delegate들은 칸보다 오래
// 산다: 노드가 사라진 뒤 부르면 current는 빈 id이고 onChanged는 아무 일도 하지 않는다.
struct GraphAssetFieldArgs {
    Allocator* allocator = nullptr;
    SharedPtr<ui::TextShaper> shaper;
    float fontSize = 0.0f;
    // 고를 수 있는 대표 객체 타입이다(파생 포함). 0이면 모든 타입이다.
    TypeId assetType{};
    Delegate<AssetId()> current;
    // 사용자가 고른 에셋이다. null은 비우기다.
    Delegate<void(AssetId)> onChanged;
    // 거짓이면 보이기만 한다.
    Delegate<bool()> enabled;
};

// 공장이 만든 칸이다. refresh는 current와 enabled를 다시 읽어 보인다.
struct GraphAssetField {
    SharedPtr<ui::Element> element;
    Delegate<Result<void>()> refresh;
};

using GraphAssetFieldFactory = Delegate<Result<GraphAssetField>(GraphAssetFieldArgs&&)>;

} // namespace rocks::editor
