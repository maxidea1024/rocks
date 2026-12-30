#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <LocalizationTools/TextSync.h>
#include <Object/ObjectHandle.h>

// 열린 패키지 하나에서 에셋 문구를 모은다(Docs/Design/Localization 7.3절 "LZ5c3c 구현 규칙").
// 패키지의 outermost 객체와 그 안 객체(CollectInners — 같은 에셋)의 값을 리플렉션 값 순회로 훑어
// 에셋 문구(Localized)는 `TextSyncText`로, 코드 문구(CodeLiteral)는 키와 자리로 돌려준다. 결과의
// texts는 호출하는 쪽(LZ5c3d 호스트)이 Content 아래 첫 폴더의 `TextSyncDomain`에 넣어
// `SyncTextFiles`(TextSyncAssets::Sync)에 넘긴다.
//
// 사용 예:
//   AssetTextGatherInput input;
//   input.registry = &registry;
//   input.access = &access;
//   input.package = package;                 // 패키지의 outermost 객체
//   input.asset = "/Game/UI/Shop 0d6f…";     // `<논리 경로> <AssetId 표준형>`
//   input.file = "Content/UI/Shop.rasset";   // 진단 위치
//   AssetTextGatherResult gathered;
//   if (auto done = GatherAssetTexts(input, gathered); !done) { /* 그 오류 */ }
//   for (TextSyncText& text : gathered.texts) { /* domain.texts에 옮긴다 */ }
namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;

namespace reflection_text {
class TextReferenceResolver;
} // namespace reflection_text

// 모으기의 입력이다. 모든 포인터와 글자는 빌린다(호출 동안 살아 있어야 한다).
struct AssetTextGatherInput {
    // 패키지를 연 Registry와 그 소유 스레드 접근이다(null이면 InvalidArgument).
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    // 패키지의 outermost 객체다(그 안 객체를 함께 훑는다).
    ObjectHandle package;
    // 모은 문구의 `asset`(`<논리 경로> <AssetId 표준형>` — 같은 에셋이면 같은 글자, 비면
    // InvalidArgument)이다.
    StringView asset;
    // 모은 문구의 진단 위치 `file`(에셋 파일의 보이는 경로, 행 0 — 비면 InvalidArgument)이다.
    StringView file;
    // 본문 노드 글자다(LZ5c3d2b — 레벨·Prefab 본문의 Outer 없는 노드마다 모을 때 그 노드를 가린다:
    // `Level`, entity Guid·NodeGuid 표준형). 비어 있지 않으면 자리 글자 앞에 `<node>/`를 붙인다.
    // `/`를 담으면 InvalidArgument다(첫 `/`로 가르므로).
    StringView node;
    // Soft 키 Map 자리의 키 글자를 짓는 resolver다(없으면 ReflectionText 규칙대로 36자 AssetId).
    reflection_text::TextReferenceResolver* resolver = nullptr;
};

// 코드 문구(CodeLiteral) 자리 하나다. key는 코드 문구 키, field는 자리 글자(`texts`의 field와 같은
// 꼴)다. LZ5c3e text-check가 없는 키를 이 자리로 알린다.
struct AssetCodeTextUse {
    ROCKS_LOCALIZATIONTOOLS_API AssetCodeTextUse() noexcept;

    String key;
    String field;
};

// 모은 결과다. texts는 에셋 문구(key = id 표준형 36자, source·asset·field·file, 행·열 0 —
// note·maxChars·context는 비어 있다), codeTexts는 코드 문구 자리다. 순서는 객체 순(DepthFirst)과
// 객체 안 순회 순서(필드 schema 순·원소 순·Map 저장 순)다.
struct AssetTextGatherResult {
    ROCKS_LOCALIZATIONTOOLS_API AssetTextGatherResult() noexcept;

    Array<TextSyncText> texts;
    Array<AssetCodeTextUse> codeTexts;
};

// input.package와 그 안 객체의 Text 값을 모아 out에 쓴다(out의 앞 내용은 지운다). Transient
// 경로(값 순회의 Report 용도)와 EditorOnly 경로(쿠킹된 게임에 없는 값)는 모으지 않는다. 빈 Text·
// Invariant·조합 문구(Format·숫자 이력)·메타데이터 문구도 모으지 않는다.
//
// 자리 글자(field)는 `<객체 경로>:<속성 경로>`다. 객체 경로는 ObjectRegistry::GetObjectPath이고
// 비면(outermost·대표 자식) `<속성 경로>`만이다. 속성 경로는 FormatPropertyPath의 정규 글자(예:
// `lines[2]`, `byName["a b"]`, `slot.caption`)라 ParsePropertyPath로 되읽을 수 있다. input.node가
// 있으면 그 앞에 `<node>/`가 붙는다(`3f…/Body.Socket:label`).
//
// 스레드: 패키지 객체의 소유 스레드에서 부른다(값 순회·경로 연산 규칙). 순회 중 객체를 바꾸지
// 않는다.
//
// 오류: registry·access가 null이거나 asset·file이 비거나 node가 `/`를 담으면 InvalidArgument. 객체
// 모으기·값 순회·자리 글자 짓기의 오류와 할당 실패는 그 오류다. 실패하면 out의 두 목록은 비어 있다.
//
// 수명: 결과 문자열은 문구 allocator(TextAllocator)가 가진다. 객체·Registry를 붙잡지 않는다.
ROCKS_LOCALIZATIONTOOLS_API Result<void> GatherAssetTexts(const AssetTextGatherInput& input,
                                                          AssetTextGatherResult& out) noexcept;

} // namespace rocks
