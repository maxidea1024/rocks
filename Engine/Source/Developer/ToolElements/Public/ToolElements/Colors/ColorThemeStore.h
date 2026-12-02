#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <ToolElements/Colors/ColorTheme.h>

namespace rocks::ui {

// 테마·최근 색 한도·이름이다(Docs/Design/UiToolkit 25.7·25.11절 — UE SColorThemes: 최근 색
// (3 − 1)·16 + 14, 이름 128자, 새 테마 "New Theme", 복제 "{0} Copy").
inline constexpr usize MaxRecentColors = 46;
inline constexpr usize MaxThemeNameLength = 128;
inline constexpr StringView DefaultColorThemeName = "New Theme";
inline constexpr StringView ColorThemeCopySuffix = " Copy";
// 저장 형식 버전이다(25.7절 저장 형식).
inline constexpr int64 ColorThemeFormatVersion = 1;

// 테마 이름으로 쓸 수 있는지다 — 비지 않은 올바른 UTF-8이고 128자(코드 포인트) 이하다(UE
// MaximumLength는 글자 수다).
ROCKS_TOOLELEMENTS_API bool IsValidColorThemeName(StringView name) noexcept;

// 색 테마와 최근 색이다(Docs/Design/UiToolkit 25.7절 — UE SColorThemes의 전역 static + ini 대신
// 앱이 하나 만들어 선택기에 넘기는 객체). 색은 HSV다. 바꿀 때마다 Revision이 오르고 바뀜
// 구독자(앱의 저장, 열린 테마 막대들)를 등록 순서로 부른다. 읽기·쓰기는 Serialize(엄격
// JSON)·Deserialize(JSON5)이고 파일 위치는 앱이 정한다.
//
// 사용 예:
//   ColorThemeStore themes(allocator);
//   if (auto loaded = themes.Deserialize(fileText); !loaded) { Log(...); }   // 기본 상태로 시작
//   (void)themes.AddOnChanged(Delegate<void()>::CreateLambda([&]() noexcept { Save(themes); }));
class ROCKS_TOOLELEMENTS_API ColorThemeStore {
public:
    explicit ColorThemeStore(Allocator& allocator) noexcept;
    ColorThemeStore(const ColorThemeStore&) = delete;
    ColorThemeStore& operator=(const ColorThemeStore&) = delete;

    usize ThemeCount() const noexcept;
    const ColorTheme& Theme(usize index) const noexcept;
    Span<const LinearColor> Recents() const noexcept;
    // 지금 테마다(비어 있으면 최근 색 — UE CurrentTheme, 기본 최근 색).
    Optional<usize> CurrentTheme() const noexcept;
    // 범위 밖이면 InvalidArgument다.
    Result<void> SelectTheme(Optional<usize> index) noexcept;

    // 지금 테마 맨 앞에 색을 더한다(UE AddNewColorBlock — 맨 앞 색과 같으면(1e-4) 더하지 않고
    // 거짓). 지금이 최근 색이면 InvalidArgument다.
    Result<bool> AddColor(LinearColor hsv) noexcept;
    // 테마 색을 지운다·맨 앞으로 옮긴다·레이블을 정한다. 범위 밖이면 InvalidArgument다.
    Result<void> RemoveColor(usize theme, usize index) noexcept;
    Result<void> MoveColorToFront(usize theme, usize index) noexcept;
    Result<void> SetColorLabel(usize theme, usize index, StringView label) noexcept;
    // 테마 색을 index 자리(0..색 수)에 넣는다(테마 막대 끌어 놓기 — 29.6절, UE InsertNewColor).
    // 범위 밖이거나 색이 유한하지 않으면 InvalidArgument다.
    Result<void> InsertColor(usize theme, usize index, LinearColor hsv, StringView label) noexcept;
    // 최근 색 맨 앞에 넣는다. 같은 색(1e-4)이 있으면 맨 앞으로 옮긴다(Rocks 결정 — UE는 중복 검사가
    // 없다). 46개를 넘으면 마지막을 버린다.
    Result<void> AddRecent(LinearColor hsv) noexcept;

    // 새 테마("New Theme", 겹치면 " N")를 만들어 고르고 그 번호다. 번호·" Copy"를 붙여 128자를
    // 넘으면 바탕 이름 끝을 자른다.
    Result<usize> CreateTheme() noexcept;
    // 테마를 레이블까지 복제("{0} Copy")해 고르고 그 번호다.
    Result<usize> DuplicateTheme(usize index) noexcept;
    // 이름을 바꾼다. 다른 테마와 겹치면 " N"을 붙인다(UE MakeUniqueThemeName).
    // IsValidColorThemeName이 아니거나 범위 밖이면 InvalidArgument다.
    Result<void> RenameTheme(usize index, StringView name) noexcept;
    // 테마를 지우고 늘 최근 색으로 간다(UE 1246–1259행). 하나도 없으면 기본 테마를 만든다.
    Result<void> DeleteTheme(usize index) noexcept;

    // 엄격 JSON으로 쓴다(25.7절 저장 형식).
    Result<void> Serialize(String& out) const noexcept;
    // JSON5로 읽는다. 파일 순서를 지키고 근사 중복은 버리며 최근 색은 46개로 자른다. 테마가 없으면
    // 기본 테마를 만든다. 문법·모양이 틀리거나 테마 이름이 겹치면 CorruptData이고 원인을 경고
    // 로그로 남기며 기본 상태로 시작하고 HasUnsavedCorruptSource를 켠다(앱이 첫 저장 전에 원본을
    // 남긴다).
    Result<void> Deserialize(StringView text) noexcept;
    bool HasUnsavedCorruptSource() const noexcept;
    void ClearCorruptSource() noexcept;

    uint64 Revision() const noexcept;
    // 바뀜 구독이다(바뀐 뒤 부른다). 구독자는 저장소보다 먼저 사라지면 RemoveOnChanged로 끊는다.
    // 등록 실패(할당)는 그 오류다.
    Result<DelegateHandle> AddOnChanged(Delegate<void()>&& callback) noexcept;
    void RemoveOnChanged(DelegateHandle handle) noexcept;

private:
    Result<void> EnsureDefaultTheme() noexcept;
    Result<usize> AppendTheme(StringView baseName) noexcept;
    bool HasThemeNamed(StringView name, Optional<usize> except) const noexcept;
    // baseName(겹치면 " N", 128자로 자름)을 out에 쓴다. except 테마는 겹침에서 뺀다.
    Result<void> MakeUniqueName(String& out, StringView baseName,
                                Optional<usize> except) const noexcept;
    void Changed() noexcept;

    Allocator& allocator_;
    Array<ColorTheme> themes_;
    Array<LinearColor> recents_;
    Optional<usize> current_{};
    bool corruptSource_ = false;
    uint64 revision_ = 0;
    MulticastDelegate<void()> changed_;
};

} // namespace rocks::ui
