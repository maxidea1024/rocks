#pragma once

#include <AssetCommandlets/AssetCommandletSupport.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/CultureTag.h>
#include <Object/AssetId.h>
#include <TextCatalog/CatalogInspection.h>

// 녹음 대본 명령 둘이 함께 쓰는 부분이다(Docs/Design/AudioSystem 3.59.5절): 인자 읽기, 한 언어의
// 글자 찾기, 대사 줄에서 녹음 단위 모으기. 모듈 안에서만 쓴다.
namespace rocks {

class DialogueLine;
class Text;

} // namespace rocks

namespace rocks::dialogue_script {

// 녹음 코드의 글자 수다(소문자 16진 — 해시 앞 6 byte).
inline constexpr usize RecordingCodeLength = 12;

// `--이름=값` 인자 하나다. value가 비어 있지 않으면 이미 읽은 것이다(같은 인자 둘은 오류).
struct ScriptOption {
    StringView prefix;
    StringView* value = nullptr;
};

// args를 options로 읽는다. 모르는 인자·같은 인자 둘·빈 값이면 거짓이다.
bool ParseScriptOptions(Span<const StringView> args, Span<const ScriptOption> options) noexcept;

// 명령이 다루는 언어다.
struct ScriptCulture {
    CultureTag tag;
    // 원문 언어(en)인지다.
    bool source = false;
};

// text(`--culture=` 값)를 언어로 읽는다. 원문 언어나 번역 언어가 아니면 거짓이고 reason이 그
// 까닭이다(정적 문자열).
bool ParseScriptCulture(StringView text, ScriptCulture& out, StringView& reason) noexcept;

// 한 언어의 확정한 번역을 찾는다. 원문 언어는 파일을 읽지 않는다.
class ScriptTexts {
public:
    explicit ScriptTexts(Allocator& allocator) noexcept
        : allocator_(&allocator), current_(allocator) {
    }

    // 엔진·프로젝트의 번역 파일을 읽는다. 오류: 파일 읽기·할당 실패.
    Result<void> Load(const ProjectLayout& layout, const ScriptCulture& culture) noexcept;

    // 읽은 번역 파일의 오류 수다(파일·항목 오류와 자리 표시 등 번역문 검사 오류 —
    // text-check가 알리는 것과 같다).
    usize ErrorCount() const noexcept {
        return inspection_.errorCount + inspection_.findingErrors;
    }

    // text의 이 언어 글자를 out에, 번역 파일 키(번역하지 않는 글자면 빈 값)를 key에 둔다. 확정한
    // 지금 번역이 없으면 거짓이고 out은 비어 있다. 전제: text는 보일 글자가 있다. 오류: 저장할 수
    // 없는 Text Unsupported, 할당 실패.
    Result<bool> Find(const Text& text, String& out, String& key) const noexcept;

private:
    Allocator* allocator_;
    // 원문 언어다(Load 전에도 원문으로 본다).
    bool source_ = true;
    TextCatalogInspection inspection_;
    // inspection_.sources와 같은 순서의 확정 번역 항목 색인이다(없으면 IndexNone).
    Array<usize> current_;
};

// 대사 줄 하나다(열었다 닫은 에셋의 사본).
struct ScriptLine {
    explicit ScriptLine(Allocator& allocator) noexcept
        : path(allocator), name(allocator), direction(allocator) {
    }

    AssetId id{};
    String path;
    String name;
    String direction;
};

// 녹음 단위가 맡는 문맥 하나다.
struct ScriptContext {
    uint32 index = 0;
    // 걸린 clip이다(없으면 null).
    AssetId clip{};
};

// 녹음 단위 하나다(줄, 말하는 이, 말하는 글자).
struct ScriptUnit {
    explicit ScriptUnit(Allocator& allocator) noexcept
        : code(allocator), key(allocator), text(allocator), contexts(allocator),
          targets(allocator) {
    }

    // Script::lines 색인이다.
    usize line = 0;
    AssetId speaker{};
    String code;
    String key;
    // 이 언어의 글자다(translated가 거짓이면 빈 값).
    String text;
    bool translated = false;
    // 코드가 다른 줄의 단위와 겹친다(녹음을 가릴 수 없어 다루지 않는다).
    bool conflicted = false;
    Array<ScriptContext> contexts;
    // 듣는 이다(처음 나온 순서, 겹치지 않는다).
    Array<AssetId> targets;
};

struct Script {
    explicit Script(Allocator& allocator) noexcept : lines(allocator), units(allocator) {
    }

    Array<ScriptLine> lines;
    Array<ScriptUnit> units;
    // 말하는 이나 글자가 비어 뺀 문맥 수다.
    usize incomplete = 0;
    // 열지 못했거나 코드가 겹친 줄 수다(줄마다 진단을 냈다).
    usize failed = 0;
};

// under(비면 /Game) 아래 DialogueLine을 하나씩 열어 녹음 단위를 모으고 닫는다. 언어별 판 폴더의
// 줄은 보지 않는다. 열지 못한 줄은 command 이름의 진단 줄을 내고 failed로 센다. 반환 false는
// under가 논리 폴더가 아니거나 DialogueLine 타입이 없는 것이다(진단을 냈다). 오류: 할당·출력 실패.
Result<bool> GatherScript(CommandletOutput& output, commandlet_host::EditSession& session,
                          StringView command, StringView under, const ScriptTexts& texts,
                          Script& out) noexcept;

// 말하는 이와 이 언어의 글자가 같은 단위들이다(녹음 하나를 나눠 쓴다 — 줄이 달라도 된다).
struct ScriptGroup {
    // ScriptGroups::units의 범위다.
    usize first = 0;
    usize count = 0;
};

struct ScriptGroups {
    explicit ScriptGroups(Allocator& allocator) noexcept : units(allocator), groups(allocator) {
    }

    // Script::units 색인이다(묶음마다 이어지고, 묶음 안은 색인 순).
    Array<usize> units;
    Array<ScriptGroup> groups;
};

// 글자가 있고 코드가 겹치지 않은 단위를 묶는다. 오류: 할당 실패.
Result<void> GroupUnits(const Script& script, ScriptGroups& out) noexcept;

// 번역 파일에 오류가 있으면 그 수를 표준 오류에 알린다(오류가 난 항목은 번역이 없는 것이 된다).
// 오류: 할당·출력 실패.
Result<void> WarnTranslationErrors(CommandletOutput& output, Allocator& allocator,
                                   StringView command, const ScriptCulture& culture,
                                   const ScriptTexts& texts) noexcept;

// 녹음 이름 `<줄 이름>_<코드>`를 out에 붙인다. 오류: 할당 실패.
Result<void> AppendRecordingName(const Script& script, const ScriptUnit& unit,
                                 String& out) noexcept;

// name이 `_<코드>`로 끝나면 그 코드 뷰, 아니면 빈 뷰다(대소문자는 가리지 않고 받는다).
StringView RecordingCodeOf(StringView name) noexcept;

// clip 경로의 culture 판 경로(`<마운트>/Localized/<언어>/<나머지>` — clip과 같은 마운트)다. 오류:
// clip이 프로젝트 소유 마운트(`/Game`·프로젝트 플러그인)의 원본 경로가 아니면 InvalidArgument, 경로
// 상한, 할당 실패.
Result<LogicalPath> LocalizedClipPath(const ProjectLayout& layout, Allocator& allocator,
                                      const LogicalPath& clip, const CultureTag& culture) noexcept;

// 이 명령이 연 패키지를 모두 닫는다(명령은 열린 것 없이 시작한다). 오류: 닫기 실패.
Result<void> ClosePackages(commandlet_host::EditSession& session) noexcept;

} // namespace rocks::dialogue_script
