#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorCategorySection.h>
#include <Inspector/InspectorLayoutBuilder.h>

// 클래스 배치 사용자 정의다(Docs/Design/RocksStrata 29장 STD112·ST6d 세부 2 — UE
// RegisterCustomClassLayout·IDetailLayoutBuilder). 다른 Editor 모듈이 클래스 TypeId마다 배치 함수를
// 등록하면 Inspector가 행을 짓기 전에 기준 타입의 조상부터 자신까지 그 함수를 불러 범주 우선순위·
// 숨김을 정한다.
namespace rocks::editor {

// EditorFramework/Shell/AssetDetailsLayout.h다(보기 하나의 배치 — 29장 ST6d4).
struct InspectorInstanceLayout;

// 등록부 하나가 받는 배치 함수 수의 상한이다(넘으면 CapacityExceeded).
inline constexpr usize InspectorMaxClassLayouts = 1024;

// 등록부 하나가 받는 구획 표 줄 수의 상한이다(넘으면 CapacityExceeded).
inline constexpr usize InspectorMaxCategorySections = 4096;

// 조상 사슬 깊이 상한이다(배치를 부를 때 — 넘으면 CapacityExceeded, 깨진 타입 고리 방어).
inline constexpr usize InspectorMaxLayoutDepth = 64;

// 배치 함수다(오류를 돌려주면 그 함수의 기록만 버리고 Inspector가 Warning을 남긴다 — 다른 배치는
// 계속).
using InspectorClassLayoutFunction = Result<void> (*)(InspectorLayoutBuilder& layout) noexcept;

// 상태를 잡는 배치 함수다(29장 개정 62). 오류의 뜻은 InspectorClassLayoutFunction과 같다. 잡은
// 상태는 UnregisterOwner까지 산다.
using InspectorClassLayoutCall = Delegate<Result<void>(InspectorLayoutBuilder& layout)>;

// 클래스 배치 등록부다(29장 ST6d 세부 2 — 모듈이 쥐고 보기에 준다). 같은 타입에 owner가 다른
// 함수 여럿을 둘 수 있다(등록 순서로 부른다). 값 칸 등록부처럼 owner로 지운다. 소유 스레드
// 전용이다.
//
// 사용 예:
//   layouts.Register(TypeIdOf<LampComponent>(), "LampEditor", &LayoutLamp);
//   // 모듈의 상태(켜진 편집 모드 등)를 보는 배치
//   layouts.Register(TypeIdOf<LampPoint>(), "LampEditor",
//                    InspectorClassLayoutCall::CreateRaw(&details_, &LampDetails::Customize));
//   ...
//   layouts.UnregisterOwner("LampEditor");   // 모듈이 내릴 때
class ROCKS_INSPECTOR_API InspectorClassLayouts {
public:
    explicit InspectorClassLayouts(Allocator& allocator) noexcept;

    InspectorClassLayouts(const InspectorClassLayouts&) = delete;
    InspectorClassLayouts& operator=(const InspectorClassLayouts&) = delete;

    // type에 function을 owner 이름으로 등록한다. 오류: 0 type·빈 owner·null function
    // InvalidArgument, 같은 type·owner가 이미 있음 AlreadyRegistered(값 칸 등록부와 같다), 등록
    // 상한 CapacityExceeded, 할당 실패.
    Result<void> Register(TypeId type, StringView owner,
                          InspectorClassLayoutFunction function) noexcept;
    // 상태를 잡는 call을 등록한다. 배치하는 동안 등록부를 바꾸지 않는다. 오류: 빈 call은
    // InvalidArgument고 나머지는 위와 같다.
    Result<void> Register(TypeId type, StringView owner, InspectorClassLayoutCall&& call) noexcept;
    // 구획 단추의 표를 owner 이름으로 더한다(29장 ST6d32). 줄이 가리키는 글자와 배열은 빌리므로
    // UnregisterOwner까지 산다(constexpr 표). 오류: 빈 owner나 빈 type·section·categories, 격자가
    // 쓰는 section 이름("All"·"Modified")은 InvalidArgument, 상한 CapacityExceeded, 할당 실패.
    // 실패하면 하나도 더하지 않는다.
    Result<void> RegisterSections(StringView owner,
                                  Span<const InspectorCategorySection> sections) noexcept;
    // 등록된 구획 줄 수와 그 줄이다.
    usize SectionCount() const noexcept {
        return sections_.Size();
    }

    const InspectorCategorySection& SectionAt(usize index) const noexcept {
        return sections_[index].section;
    }

    // owner의 등록(배치 함수와 구획)을 모두 지우고 지운 수를 돌려준다.
    usize UnregisterOwner(StringView owner) noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

    // layout의 기준 타입 조상부터 자신까지(부모 배치 먼저 — UE와 같다) 등록된 함수를 부른다.
    // instances(보기 하나의 인스턴스 배치 — 29장 ST6d4)에 그 타입이 있으면 등록된 함수 대신 그것을
    // 부른다(UE DetailLayoutHelpers — 인스턴스 배치가 먼저). 함수 오류는 그 기록을 버리고
    // Warning이다(타입 도구 이름·owner·오류). 오류: 조상 타입 조회 오류, 할당 실패.
    Result<void> Apply(InspectorLayoutBuilder& layout, TypeRegistry& types,
                       Span<const InspectorInstanceLayout> instances = {}) const noexcept;

private:
    struct Entry {
        TypeId type{};
        String owner;
        InspectorClassLayoutCall call;
    };

    struct SectionEntry {
        String owner;
        InspectorCategorySection section;
    };

    Allocator& allocator_;
    Array<Entry> entries_;
    Array<SectionEntry> sections_;
};

} // namespace rocks::editor
