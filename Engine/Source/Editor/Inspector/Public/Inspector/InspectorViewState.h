#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <ToolElements/PropertyGrid/PropertyGridViewOptions.h>

namespace rocks::editor {

// Inspector 보기 하나(viewId)의 기억이다(Docs/Design/RocksStrata 29장 ST6c1 세부 8 — UE
// DetailsView의 GConfig 몫): 보기 설정(바뀐 것만·고급 모두·범주 맞음·구획), 행 펼침, 타입마다 고른
// 구획(ST6d32). 보기를 닫았다
// 다시 만들어도 같은 상태를 쓰려고 보기 밖(Inspector 모듈 — viewId마다 하나)이 쥔다. 편집기 사용자
// 설정 파일 저장은 후속(29.7절)이다. 펼침 키는 행 persistId이고 고급 펼침은 끝에
// InspectorAdvancedExpansionSuffix를 붙인다(격자 MakePersistKey에서 viewId를 뗀 모양). 소유
// 스레드(편집기 UI 스레드) 전용이고 쓰는 보기보다 오래 산다.
//
// 사용 예:
//   InspectorViewState state(allocator);
//   (void)view->Initialize({.editors = &editors, .state = &state});
class ROCKS_INSPECTOR_API InspectorViewState {
public:
    explicit InspectorViewState(Allocator& allocator) noexcept;

    InspectorViewState(const InspectorViewState&) = delete;
    InspectorViewState& operator=(const InspectorViewState&) = delete;

    const ui::PropertyGridViewOptions& ViewOptions() const noexcept {
        return options_;
    }

    void SetViewOptions(const ui::PropertyGridViewOptions& options) noexcept {
        options_ = options;
    }

    // key 행의 기억한 펼침이다(기억이 없으면 빈 값 — 격자 기본을 쓴다).
    Optional<bool> Expansion(StringView key) const noexcept;
    // key 행의 펼침을 기억한다. 오류: 빈 키 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> SetExpansion(StringView key, bool expanded) noexcept;
    // 기억한 펼침 수다(시험).
    usize ExpansionCount() const noexcept {
        return expansions_.Count();
    }

    // type(도구 이름)에서 고른 구획의 이름들이다(기억이 없거나 All이면 비었다). 다음
    // SetSections까지 쓴다.
    Span<const String> Sections(StringView type) const noexcept;
    // type에서 고른 구획을 기억한다. 오류: 빈 type InvalidArgument, 할당 실패 — 실패하면 기억이
    // 그대로다.
    Result<void> SetSections(StringView type, Span<const String> sections) noexcept;

private:
    Allocator& allocator_;
    ui::PropertyGridViewOptions options_{};
    HashMap<String, bool> expansions_;
    HashMap<String, Array<String>> sections_;
};

// 고급 펼침 기억 키의 끝이다(UE DetailCategoriesAdvanced — 격자 MakePersistKey와 같은 끝).
inline constexpr StringView InspectorAdvancedExpansionSuffix = "/Advanced";

} // namespace rocks::editor
