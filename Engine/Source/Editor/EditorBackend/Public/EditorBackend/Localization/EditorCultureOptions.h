#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Localization/CultureOptionsSource.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::editor {

// 에디터 UI 언어의 후보 함수를 가진 타입이다(Docs/Design/Localization 8.4절 LZ5e5a2 — UE Region &
// Language 절의 Editor Language 후보 GetLocalizedCultureNames(Editor)). 설정 struct는 함수를 가질
// 수 없어 따로 둔다(PreviewCultureOptions와 같다). 객체로 쓰지 않는다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_EDITORBACKEND_API EditorCultureOptions final : public Object {
    ROCKS_GENERATED_BODY()

public:
    // RegionAndLanguageSettings::editorLanguage의 후보다(Options). 원문 언어 태그(en)를 먼저 두고
    // 그 뒤 걸린 출처의 언어들이다(출처가 준 원문 언어 태그는 빼서 한 번만). 출처가 없거나 실패하면
    // 원문 언어 하나다. 배열은 후보 전용 프로세스 allocator(SystemAllocator — 프로세스 끝까지
    // 산다)다. 할당 실패면 Error 로그 뒤 그때까지 채운 것이다. 셸 스레드에서 부른다(출처 등록과
    // 같은 스레드).
    //
    // 사용 예(Inspector가 Options로 부른다):
    //   const Array<String> options = EditorCultureOptions::EditorLanguages();  // {"en", "ko"}
    ROCKS_FUNCTION(Pure) static Array<String> EditorLanguages() noexcept;

    // RegionAndLanguageSettings::editorFormatCulture의 후보다(Options — 8.8절 LZ10d): 표기 데이터가
    // 있는 모든 언어(CultureRules::ListCultures, 태그 순). 출처와 무관하다. 배열과 할당 실패는
    // EditorLanguages와 같다.
    //
    // 사용 예(Inspector가 Options로 부른다):
    //   const Array<String> options = EditorCultureOptions::EditorFormatCultures();
    ROCKS_FUNCTION(Pure) static Array<String> EditorFormatCultures() noexcept;

    // 후보 출처를 건다(셸이 RunShell 동안 에디터 UI 번역 서비스로 건다 — 엔진 번역만). 오류: list가
    // null InvalidArgument, 이미 걸려 있음 AlreadyExists. 셸 스레드 전용이다.
    static Result<void> SetSource(const CultureOptionsSource& source) noexcept;

    // 건 출처를 푼다(없으면 아무 일도 없다). 출처 state가 사라지기 전에 부른다. 셸 스레드 전용이다.
    static void ClearSource() noexcept;
};

} // namespace rocks::editor
