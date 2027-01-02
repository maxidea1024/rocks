#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Localization/Loc.h>

namespace rocks::editor {

// 한 타입의 범주들을 Inspector 구획 단추에 넣는 표의 한 줄이다(Docs/Design/RocksStrata 29장 ST6d32
// — UE FPropertyEditorModule::FindOrCreateSection·FPropertySection::AddCategory). 파생 타입에도
// 적용된다. 한 범주가 여러 구획에 들 수 있고, 같은 section을 여러 타입이 나누어 채울 수 있다.
//
// - type: 타입의 도구 이름이다("StaticMeshComponent"). 모듈이 그 타입에 기대지 않아도 된다.
// - section: 고름을 기억하는 이름이다. "General"은 늘 맨 앞이고 나머지는 order, 이름 순서다.
//   "All"과 "Modified"는 격자의 것이라 쓰지 못한다.
// - categories: 맨 위 범주 이름들이다. 빈칸과 대소문자는 가리지 않는다.
//
// 사용 예:
//   constexpr StringView LampCategories[] = {"Lamp", "Bulb"};
//   constexpr InspectorCategorySection LampSections[] = {
//       {.type = "LampComponent", .section = "General",
//        .name = Loc("LampEditor.Section.General", "General"), .categories = LampCategories}};
//   layouts.RegisterSections("LampEditor", LampSections);
struct InspectorCategorySection {
    StringView type{};
    StringView section{};
    TextLiteral name;
    Span<const StringView> categories{};
    int32 order = 0;
};

} // namespace rocks::editor
