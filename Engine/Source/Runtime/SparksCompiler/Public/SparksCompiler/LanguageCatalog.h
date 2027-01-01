#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/Symbols.h>

// 컴파일러가 아는 언어 단어 목록이다(Docs/Design/SparksTools/07-EditorFeatures.ko.md 11.6절 — 언어
// 서버 자동완성). 검사가 쓰는 표를 그대로 내보낸다: hook은 이 목록이 정본이고(CheckEvents가 이
// 목록으로 검사한다), attribute는 attribute 규칙 표(CheckContexts), 키워드는 lexer 키워드 표를
// 읽는다. 사본 표를 두지 않는다(T13 — 도구와 검사가 같은 목록을 본다).
//
// 사용 예:
//   for (const LanguageHook& hook : LanguageHooks()) {
//       if (!hook.fullOnly || profile == Profile::Full) {
//           Offer(hook.name, HookParameterText(hook.parameters));
//       }
//   }
//
// 수명: 글자는 정적 자료다(프로그램 내내 유효). 스레드: 어디서 불러도 된다.

namespace rocks::sparks {

// hook의 인자 모양이다(Docs/Design/SparksLanguage 5.1절).
enum class HookParameters : uint8 {
    None,      // ()
    Tick,      // (dt: float)
    Trigger,   // (other: Actor, trigger: PrimitiveComponent)
    Collision, // (other: Actor, hit: HitResult)
};

// 수명 hook 하나다. fullOnly는 core 패키지에서 쓸 수 없음(S1113 — `Validate`)이다.
struct LanguageHook {
    StringView name;
    HookParameters parameters;
    bool fullOnly;
};

// attribute·키워드 하나다. fullOnly는 core 패키지에서 쓸 수 없음(1.3절 full 목록 — S1113)이다.
struct LanguageWord {
    StringView name;
    bool fullOnly;
};

// attribute 인자 하나다(`@net(OwnerOnly, Min: 0)`의 `OwnerOnly`·`Min:`). label이 `:`으로 끝나면
// 이름 지정 인자이고 아니면 짧은 이름이다.
struct LanguageAttributeArgument {
    StringView attribute; // attribute 이름(`net`)
    StringView label;     // 원문에 쓰는 글자(`OwnerOnly`, `Min:`)
    uint8 stage;          // 자리 순서 — 더 큰 stage의 인자 뒤에는 쓸 수 없다(이름 지정은 모두 같다)
    bool needsFirst;      // 앞에 첫 인자가 있어야 한다
    StringView firstWord; // 첫 인자가 있으면 이 이름이어야 한다(빈 글자는 상관없음)
    bool fullOnly;        // core 패키지에서 쓸 수 없다(S1113)
    StringView help;      // 뜻(영어 한두 문장 — 언어 서버의 완성·hover)
    StringView excludes;  // 앞에 이 이름이 있으면 쓸 수 없다(빈 글자는 없음)
    bool classOnly = false; // struct 필드에는 쓸 수 없다(값을 줄이는 `@net` 인자만 쓴다)
};

// Unity 이름 하나와 대응하는 Rocks 이름이다(SL 13절). hook이면 수명 hook 이름, 아니면 엔진 함수
// 이름(`GetComponent` → `Find`)이다.
struct UnityAlias {
    StringView unity;
    StringView rocks;
    bool hook;
};

// core 패키지에서 쓸 수 없는 prelude 타입 이름이다(`Class<T>` — S1113).
inline constexpr StringView FullOnlyPreludeTypeName = "Class";

// 수명 hook 전부다(5.1절 순서).
ROCKS_SPARKSCOMPILER_API Span<const LanguageHook> LanguageHooks() noexcept;

// 인자 모양의 원문 표기다(`(dt: float)`, 인자 없음은 `()`).
ROCKS_SPARKSCOMPILER_API StringView HookParameterText(HookParameters parameters) noexcept;

// attribute 전부다(attribute 규칙 표 순서). index가 범위 밖이면 빈 이름이다.
ROCKS_SPARKSCOMPILER_API uint32 LanguageAttributeCount() noexcept;
ROCKS_SPARKSCOMPILER_API LanguageWord LanguageAttributeAt(uint32 index) noexcept;

// 짧은 이름·이름 지정 인자를 받는 attribute(`@edit`·`@net`·`@rpc`·`@tick`·`@cvar`)의 인자
// 전부다(attribute마다 자리 순서). 이름 지정 인자의 값(`Phase: PostPhysics`)은 넣지 않는다.
ROCKS_SPARKSCOMPILER_API Span<const LanguageAttributeArgument>
LanguageAttributeArguments() noexcept;

// 키워드 전부다(lexer 표 순서). index가 범위 밖이면 빈 이름이다.
ROCKS_SPARKSCOMPILER_API uint32 LanguageKeywordCount() noexcept;
ROCKS_SPARKSCOMPILER_API LanguageWord LanguageKeywordAt(uint32 index) noexcept;

// name과 비슷한 hook·attribute 이름이다(ASCII 대소문자 무시 편집 거리 2 이하 중 가장 가까운 것,
// 같으면 목록 순서의 앞 — S0803·S0620의 수정 예와 언어 서버 빠른 수정이 같은 제안을 쓴다). 없으면
// 빈 글자다.
ROCKS_SPARKSCOMPILER_API StringView SimilarHook(StringView name) noexcept;
ROCKS_SPARKSCOMPILER_API StringView SimilarAttribute(StringView name) noexcept;

// Unity 이름 대응 전부다.
ROCKS_SPARKSCOMPILER_API Span<const UnityAlias> UnityAliases() noexcept;

// 언어 소유 이름 전부다(내장 타입·prelude 타입·prelude 값·검증 리터럴 — binding schema 타입
// 이름으로 쓸 수 없다). 메타 컴파일러의 이름 표(Programs/Rocks.MetaCompiler/SparksNames.json)가 이
// 목록과 같은지 시험이 본다(Docs/Design/SparksBinding.ko.md B6). index가 범위 밖이면 빈 이름이다.
ROCKS_SPARKSCOMPILER_API uint32 LanguageOwnedNameCount() noexcept;
ROCKS_SPARKSCOMPILER_API StringView LanguageOwnedNameAt(uint32 index) noexcept;

// 언어 소유 이름 밖의 예약 이름 전부다(핵심 엔진 타입·문맥 이름·RPC 접두·`Changed` — 부록 A, 사용자
// 선언과 엔진 binding 멤버 이름으로 쓸 수 없다). 메타 컴파일러 이름 표의 reservedNames가 이 목록과
// 같은지 시험이 본다(Docs/Design/SparksBinding.ko.md B13). index가 범위 밖이면 빈 이름이다.
ROCKS_SPARKSCOMPILER_API uint32 ReservedNameCount() noexcept;
ROCKS_SPARKSCOMPILER_API StringView ReservedNameAt(uint32 index) noexcept;

// 표준 복제 컨테이너 타입(`NetArray` 등)의 원소 이벤트 이름이다(`ItemAdded` — SL 14.5절). index가
// 끝을 넘었거나 다른 타입이면 빈 글자다.
//   for (uint32 at = 0; !ElementEventAt("NetMap", at).IsEmpty(); ++at) { ... }
ROCKS_SPARKSCOMPILER_API StringView ElementEventAt(StringView typeName, uint32 index) noexcept;

// 언어 이름 심볼(BuiltinType·PreludeType·PreludeValue)이 원문에 쓸 수 있는 이름인지다: 이름만
// 예약한 타입(`WorldPosition` — S0318)과 언어 이름 표 밖의 타입(문맥 이름 `Time`의 타입)은
// 거짓이다. 다른 종류의 심볼은 참이다.
ROCKS_SPARKSCOMPILER_API bool IsUsableLanguageName(const Symbol& symbol) noexcept;

} // namespace rocks::sparks
