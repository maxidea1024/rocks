#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <SparksCompiler/Diagnostic.h>
#include <SparksCompiler/Source.h>

// 리터럴 사전 파일(`*.sparkdict.json` — Docs/Design/ScriptRuntime 24장 28.2절 h-D1, 25장 29.34절
// c5-D3)이다. 엔진이 내보낸 태그·액션·CVar 이름과 에셋 경로를 담고 컴파일러가 검증 리터럴(`Tag`·
// `Action`·`CVar`·`Asset` — SL 3.5절)을 대조한다.
//
// 형식:
//   { "format": 1,
//     "tags": { "names": ["Damage", "Damage.Fire"],
//               "redirects": [{ "from": "Damage.Burn", "to": "Damage.Fire" }] },
//     "actions": { "names": ["Gameplay.Jump"] },
//     "cvars": [{ "name": "game.door.speed", "type": "float" }],
//     "assets": [{ "path": "/Game/Props/Door", "type": "PrefabAsset" }] }
// 절(`tags`·`actions`·`cvars`·`assets`)은 생략할 수 있다. 절이 없는 종류는 컴파일 때 대조하지
// 않는다(링크가 관문이다).
//
// 사용 예:
//   LiteralDictionary dictionary(allocator);
//   auto read = ReadLiteralDictionary(sources, id, diagnostics, dictionary);
//   if (read && read.Value() && dictionary.HasSection(LiteralKind::Tag)) {
//       bool known = dictionary.Contains(LiteralKind::Tag, "Damage.Fire");
//   }
//
// 수명·스레드: 생성 allocator를 빌린다. 읽기 뒤에는 바꾸지 않으므로 여러 스레드가 함께 읽어도 된다.

namespace rocks::sparks {

namespace detail {
class LiteralDictionaryReader;
} // namespace detail

// 리터럴 사전 파일 형식 번호다.
inline constexpr uint32 LiteralDictionaryFormat = 1;

// 사전으로 대조하는 리터럴 종류다(파일의 절 하나씩).
enum class LiteralKind : uint8 {
    Tag,    // `Tag("...")` — `tags`
    Action, // `Action("...")` — `actions`
    CVar,   // `CVar("...")` — `cvars`
    Asset,  // `Asset("...")` — `assets`(경로와 대표 에셋 타입 이름)
    Count
};

// CVar 값의 Sparks 타입이다(ScriptRuntime 21장 d-D4 — 사전에는 Sparks가 읽는 종류만 있다).
enum class LiteralValueType : uint8 {
    None,
    Bool,
    Int,
    Float,
    String
};

// Sparks 타입 이름(`bool`·`int`·`float`·`string`)이다. None은 빈 view다.
ROCKS_SPARKSCOMPILER_API StringView LiteralValueTypeName(LiteralValueType type) noexcept;

class ROCKS_SPARKSCOMPILER_API LiteralDictionary final {
public:
    explicit LiteralDictionary(Allocator& allocator) noexcept;

    LiteralDictionary(const LiteralDictionary&) = delete;
    LiteralDictionary& operator=(const LiteralDictionary&) = delete;
    LiteralDictionary(LiteralDictionary&&) noexcept = default;
    LiteralDictionary& operator=(LiteralDictionary&&) noexcept = default;
    ~LiteralDictionary() noexcept = default;

    SourceId Source() const noexcept {
        return source_;
    }

    // kind의 절이 파일에 있는지다(형식 오류 없이 읽은 파일만 뜻이 있다).
    bool HasSection(LiteralKind kind) const noexcept;

    // kind 절 값(`"tags": {...}`의 `{...}` 등)의 원문 범위다(파일 사이 절 중복의 위치). 절이
    // 없으면 빈 범위다.
    SourceSpan SectionSpan(LiteralKind kind) const noexcept;

    // kind 절의 이름 수다.
    usize Count(LiteralKind kind) const noexcept;

    // kind 절의 index번째 이름이다(byte 순, 0..Count(kind)−1 — 언어 서버 자동완성, ScriptRuntime
    // 24장 28.8절 h3-D4). 사전이 사는 동안 유효하다. 범위 밖은 Fatal(다른 절의 번호를 섞은 계약
    // 위반)이다.
    // 사용 예:
    //   for (usize at = 0; at < dictionary.Count(LiteralKind::Tag); ++at) {
    //       StringView tag = dictionary.NameAt(LiteralKind::Tag, at);
    //   }
    StringView NameAt(LiteralKind kind, usize index) const noexcept;

    // CVar 절 index번째(NameAt(LiteralKind::CVar, index))의 Sparks 타입이다. 범위 밖은 Fatal이다.
    LiteralValueType CVarTypeAt(usize index) const noexcept;

    // kind 절에 name이 있는지다(byte 같음).
    bool Contains(LiteralKind kind, StringView name) const noexcept;

    // 태그 redirect 옛 이름 name의 최종 대상이다. redirect가 아니면 빈 view다.
    StringView RedirectOf(StringView name) const noexcept;

    // CVar name의 Sparks 타입이다. 없으면 None이다.
    LiteralValueType CVarType(StringView name) const noexcept;

    // 에셋 절 index번째 경로(NameAt(LiteralKind::Asset, index))의 대표 에셋 타입 이름(binding
    // schema 이름)이다. 사전이 사는 동안 유효하다. 범위 밖은 Fatal이다.
    StringView AssetTypeAt(usize index) const noexcept;

    // 에셋 절에서 path를 런타임 조회와 같은 대소문자 무시 키(Core TryMakeNamePathKey — 29.34절
    // c5-D2)로 찾는다. 있으면 참이고 index에 NameAt 번호를 쓴다. 경로 규칙에 맞지 않는 path는
    // 없음(거짓)이다. 실패: 키를 만드는 할당 실패.
    // 사용 예:
    //   usize index = 0;
    //   auto found = dictionary.FindAsset("/game/props/door", index);
    //   if (found && found.Value()) { StringView type = dictionary.AssetTypeAt(index); }
    Result<bool> FindAsset(StringView path, usize& index) const noexcept;

    // kind 절에서 name과 가까운 이름 하나다(ASCII 대소문자만 다른 이름이 먼저, 그다음 편집 거리
    // maxDistance 이하 중 가장 가까운 것 — 같으면 byte 순 앞). 에셋 경로는 대소문자만 다르면 이미
    // 같은 경로라 편집 거리를 ASCII 대소문자 무시로 잰다. 없으면 빈 view다.
    StringView Nearest(LiteralKind kind, StringView name, usize maxDistance) const noexcept;

private:
    friend class detail::LiteralDictionaryReader;

    struct Entry {
        uint32 offset = 0;
        uint32 length = 0;
        // redirect의 대상(태그 redirect만) 또는 에셋의 대표 타입 이름이다.
        uint32 targetOffset = 0;
        uint32 targetLength = 0;
        // 에셋 경로의 대소문자 무시 키다(에셋만).
        uint32 keyOffset = 0;
        uint32 keyLength = 0;
        LiteralValueType type = LiteralValueType::None;
        SourceSpan span;
    };

    StringView Text(uint32 offset, uint32 length) const noexcept;
    const Entry* Find(const Array<Entry>& entries, StringView name) const noexcept;

    Array<char> text_;
    Array<Entry> entries_[static_cast<usize>(LiteralKind::Count)];
    Array<Entry> redirects_;  // 옛 이름 byte 순
    Array<uint32> assetKeys_; // 에셋 절 번호, 키 byte 순
    SourceSpan sections_[static_cast<usize>(LiteralKind::Count)] = {};
    bool present_[static_cast<usize>(LiteralKind::Count)] = {};
    SourceId source_;
};

// id 파일(리터럴 사전)을 읽어 out을 채운다. 형식 오류(JSON, key, format, 이름·타입 값, 절 안 이름
// 중복, redirect의 옛 이름이 태그이거나 대상이 태그가 아님)는 diagnostics에 S1121로 붙이고(오류마다
// 하나, 끝까지 읽는다) false를 돌려준다 — 그때 out의 내용은 정해지지 않는다. 파일 사이 절 중복은
// Compilation이 본다. 파일은 IsUsable()이어야 한다(아니면 InvalidArgument). 실패: 할당 실패.
ROCKS_SPARKSCOMPILER_API Result<bool> ReadLiteralDictionary(const SourceSet& sources, SourceId id,
                                                            DiagnosticList& diagnostics,
                                                            LiteralDictionary& out) noexcept;

} // namespace rocks::sparks
