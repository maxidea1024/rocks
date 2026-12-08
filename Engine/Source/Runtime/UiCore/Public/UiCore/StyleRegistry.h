#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/StyleSet.h>

namespace rocks::ui {

// 이름 있는 스타일 집합 등록부다(UE FSlateStyleRegistry — Docs/Design/UiToolkit 20.11절). 전역이
// 아니다 — 호스트가 하나 만들어 모든 Application(창·월드 위젯)에
// 준다(Application::SetStyleRegistry). 찾을 때는 집합에서 시작해 부모 이름으로 올라간다(UE
// FSlateStyleSet::ParentStyleName).
//
// 사용 예:
//   auto core = SharedPtr<StyleSet>::TryMake(allocator, allocator);
//   (void)AddCoreStyles(*core.Value());
//   (void)registry.Register(CoreStyleName, core.Value());
//   app.SetStyleRegistry(registryPtr);
//   (void)app.SetAppStyle(CoreStyleName);
class ROCKS_UICORE_API StyleRegistry {
public:
    // 부모 사슬의 깊이 상한이다(순환한 부모 이름을 막는다).
    static constexpr usize MaxParentDepth = 8;

    explicit StyleRegistry(Allocator& allocator) noexcept;

    // 같은 이름이면 바꾼다. 빈 이름·빈 집합은 InvalidArgument다.
    Result<void> Register(StringView name, const SharedPtr<StyleSet>& set) noexcept;
    void Unregister(StringView name) noexcept;
    SharedPtr<StyleSet> FindSet(StringView name) const noexcept;
    // 소유권 없이 찾는다(다음 Register·Unregister 전까지 유효). 이름은 ASCII 대소문자를 가리지
    // 않는다.
    const StyleSet* FindSetRaw(StringView name) const noexcept;

    // set에서 시작해 부모로 올라가며 name을 찾는다. 없으면 nullptr이다.
    template <typename T>
    const T* FindStyle(const StyleSet& set, StringView name) const noexcept {
        const StyleSet* current = &set;
        for (usize depth = 0; current && depth <= MaxParentDepth; ++depth) {
            if (const T* found = current->Find<T>(name)) {
                return found;
            }

            const StringView parent = current->ParentName();
            current = parent.IsEmpty() ? nullptr : FindSetRaw(parent);
        }

        return nullptr;
    }

    // 등록·해제와 등록된 집합의 값 변경을 모두 센다. 늘 늘어나기만 한다 — 집합을 바꾸거나 빼면 그
    // 집합의 revision을 기준값에 접어 넣는다(합이 줄지 않게).
    uint64 Revision() const noexcept;

private:
    struct Entry {
        String name;
        SharedPtr<StyleSet> set;
    };

    Allocator& allocator_;
    Array<Entry> sets_;
    uint64 revision_ = 0;
};

// 핵심 스타일 집합 이름이다(UE FStarshipCoreStyle "CoreStyle").
inline constexpr StringView CoreStyleName = "CoreStyle";
// 에디터 스타일 집합 이름이다(UE FStarshipEditorStyle "EditorStyle" — 부모 CoreStyle).
inline constexpr StringView EditorStyleName = "EditorStyle";
// 게임 위젯 스타일 집합 이름이다(UE FUMGCoreStyle "UMGCoreStyle" — Rocks 이름).
inline constexpr StringView GameWidgetStyleName = "GameWidgetStyle";

// CoreStyle·EditorStyle·GameWidgetStyle 세 집합을 넣은 등록부를 만든다(Docs/Design/UiToolkit
// 20.11절). 호스트가 하나 만들어 모든 Application에 준다. CoreStyle·EditorStyle은 metrics 단계로
// 만든다(42장 밀도 — GameWidgetStyle은 게임 데이터라 따르지 않는다). metrics가 IsValid가 아니면
// InvalidArgument다.
//
// 사용 예:
//   auto styles = CreateStandardStyleRegistry(allocator);
//   if (!styles) { return styles.Error(); }
//   app.SetStyleRegistry(styles.Value());
//   (void)app.SetAppStyle(EditorStyleName);
ROCKS_UICORE_API Result<SharedPtr<StyleRegistry>>
CreateStandardStyleRegistry(Allocator& allocator,
                            const StyleMetrics& metrics = DefaultStyleMetrics()) noexcept;

// 표준 등록부의 CoreStyle·EditorStyle을 metrics 단계로 새로 만들어 같은 이름으로
// 바꾼다(Docs/Design/UiToolkit 42.7절 UWS5 — 밀도 전환, GameWidgetStyle은 게임 데이터라 그대로).
// 두 집합을 다 만든 뒤에 바꾸므로 만들기가 실패하면 아무것도 바뀌지 않는다. 등록부 revision이 올라
// 붙은 모든 Application이 다음 Prepass에 부품 스타일을 다시 적용한다. 앱이 옛 집합에 직접 더한
// 항목은 새 집합에 없다(필요하면 다시 더한다). 오류: metrics가 IsValid가 아니면 InvalidArgument,
// 등록부에 CoreStyle·EditorStyle 이름이 없으면(표준 등록부가 아님) NotFound, 할당 실패는 그
// 오류다 — 실패하면 아무것도 바뀌지 않는다.
//
// 사용 예:
//   if (auto rebuilt = RebuildStandardStyles(allocator, *app.GetStyleRegistry(),
//                                            DensityStyleMetrics(StyleDensity::Comfortable));
//       !rebuilt) { ... }
ROCKS_UICORE_API Result<void> RebuildStandardStyles(Allocator& allocator, StyleRegistry& registry,
                                                    const StyleMetrics& metrics) noexcept;

} // namespace rocks::ui
