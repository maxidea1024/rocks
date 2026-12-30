#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// XML 1.0 읽기·쓰기다(Docs/Design/Localization 7.7절 "Core XML"). 번역 교환 파일(XLIFF 1.2)에
// 필요한 부분만 한다: 요소·속성·글자·미리 정한 엔티티·문자 참조·CDATA·주석·처리 명령·네임스페이스.
// DOCTYPE(DTD·외부 엔티티)은 받지 않는다 — 남이 준 파일을 읽어도 엔티티 확장·외부 파일 읽기가
// 없다.
//
// 언제 쓰나: 도구가 주고받는 XML 파일(번역 도구의 XLIFF). 엔진 데이터 형식은 JSON5다.
namespace rocks {

class StringBuilderBase;

// 요소 깊이 상한이다(루트가 1). 넘는 문서는 문법 오류다(되부름 없는 읽기지만 쓰는 쪽의 순회를
// 지킨다).
inline constexpr usize MaxXmlDepth = 256;

// 요소 하나의 속성 수(네임스페이스 선언 포함)와 열린 요소들의 네임스페이스 선언 수 상한이다.
// 넘는 문서는 문법 오류다(남이 준 파일에서 중복 속성 검사·접두 풀기가 커지지 않게 — XLIFF 요소는
// 속성이 열 남짓이다).
inline constexpr usize MaxXmlAttributes = 64;
inline constexpr usize MaxXmlNamespaceBindings = 64;

// `xml` 접두에 묶인 네임스페이스다(XML Namespaces 1.0 3절).
inline constexpr StringView XmlNamespaceUri = "http://www.w3.org/XML/1998/namespace";

enum class XmlNodeKind : uint8 {
    Element,
    Text
};

// 읽은 값의 자리다(XmlDocument::storage 안의 byte 구간). XmlDocument::View로 본다.
struct XmlSpan {
    usize offset = 0;
    usize length = 0;
};

// 속성 하나다. 값은 참조를 풀고 공백을 정규화한 값이다. line·column은 이름 첫 byte다.
struct XmlAttribute {
    XmlSpan name;         // 적힌 이름(`rocks:base`)
    XmlSpan namespaceUri; // 접두 없는 속성은 빈 값
    XmlSpan localName;    // 접두 뒤(`base`)
    XmlSpan value;
    uint32 line = 0;
    uint32 column = 0;
};

// 노드 하나다. 요소는 이름·네임스페이스·속성 범위(XmlDocument::attributes 안)를, 글자는 value를
// 쓴다. 자식은 firstChild에서 nextSibling으로 문서 순이다(없으면 IndexNone). line·column은 요소의
// `<`, 글자의 첫 byte(CDATA로 시작하면 `<![CDATA[` 뒤 첫 byte)다(1부터 — 열은 줄 첫 byte부터
// 센 byte). 빈 CDATA(`<![CDATA[]]>`)만 있어도 빈 글자 노드다.
struct XmlNode {
    XmlNodeKind kind = XmlNodeKind::Element;
    XmlSpan name;
    XmlSpan namespaceUri;
    XmlSpan localName;
    XmlSpan value;
    usize firstAttribute = 0;
    usize attributeCount = 0;
    usize parent = IndexNone;
    usize firstChild = IndexNone;
    usize nextSibling = IndexNone;
    uint32 line = 0;
    uint32 column = 0;
};

// 읽은 문서다. nodes[0]이 루트 요소다(읽기에 성공했으면 언제나 있다). 주석·처리 명령·XML
// 선언은 노드가 아니다. 이어진 글자(글자·참조·CDATA — 사이의 주석·처리 명령은 나누지 않는다)는
// 글자 노드 하나이고 공백만 있는 글자도 노드다. 네임스페이스 선언(`xmlns`·`xmlns:<접두>`)은
// 속성 목록에 넣지 않는다(요소·속성의 namespaceUri로 풀려 있다).
//
// 수명: 문서는 읽은 값의 사본(storage)을 가지므로 읽은 원문은 버려도 된다. View가 돌려준
// StringView와 FindAttribute가 돌려준 포인터는 문서를 바꾸거나 없애기 전까지만 쓴다.
class ROCKS_CORE_API XmlDocument {
public:
    // 빈 문서다. 배열과 storage는 allocator로 늘린다(TryParseXml이 채운다).
    explicit XmlDocument(Allocator& allocator) noexcept;

    // span이 가리키는 storage byte다. storage 밖을 가리키는 span은 계약 위반(Fatal)이다.
    StringView View(XmlSpan span) const noexcept {
        return StringView(storage.Data(), storage.Size()).SliceBytes(span.offset, span.length);
    }

    // 요소가 (namespaceUri, localName)인지다. 예:
    //   document.IsElement(node, "urn:oasis:names:tc:xliff:document:1.2", "trans-unit")
    bool IsElement(const XmlNode& node, StringView namespaceUri,
                   StringView localName) const noexcept;

    // 요소의 (namespaceUri, localName) 속성이다(없으면 nullptr). 접두 없는 속성은 빈 URI로 찾는다.
    // 예: `<file target-language="ko">`의 값은
    //   const XmlAttribute* language = document.FindAttribute(file, StringView(),
    //   "target-language"); if (language != nullptr) { StringView tag =
    //   document.View(language->value); }
    const XmlAttribute* FindAttribute(const XmlNode& element, StringView namespaceUri,
                                      StringView localName) const noexcept;

    Array<XmlNode> nodes;
    Array<XmlAttribute> attributes;
    Array<char> storage;
};

// 읽기 오류다. TryParseXml이 거짓을 돌려줄 때만 채우고(다시 쓰면 덮어쓴다), 자리(1부터)는 문제를
// 찾은 byte다(닫히지 않은 요소는 그 시작 태그의 `<`). message는 영어이고 원문 값은 64 byte까지만
// 넣는다(넘으면 `...`). allocator는 message를 늘린다.
struct XmlError {
    explicit XmlError(Allocator& allocator) noexcept : message(allocator) {
    }

    uint32 line = 0;
    uint32 column = 0;
    String message;
};

// text를 out(비어 있어야 한다 — 아니면 계약 위반(Fatal))에 읽는다. 첫 UTF-8 BOM은 건너뛴다.
// 문서가 XML 1.0 규칙(위 범위)을 어기면 거짓이고 error를 채운다. 줄 끝 CRLF·CR은 LF로 읽고(문자
// 참조로 쓴 CR은 그대로), 속성 값의 탭·LF는 공백이다(참조로 쓴 것은 그대로). 거짓·실패면 out은
// 비워진다. 오류: 할당 실패.
//
// 사용 예:
//   XmlDocument document(allocator);
//   XmlError error(allocator);
//   auto read = TryParseXml(bytes, document, error);
//   if (!read) { return read; }
//   if (!read.Value()) { /* error.line:error.column: error.message */ }
//   for (usize child = document.nodes[0].firstChild; child != IndexNone;
//        child = document.nodes[child].nextSibling) { ... }
ROCKS_CORE_API Result<bool> TryParseXml(StringView text, XmlDocument& out,
                                        XmlError& error) noexcept;

// 글자 내용으로 쓸 value를 out에 붙인다: `&`·`<`·`>`는 엔티티, CR은 `&#13;`(읽기의 줄 끝
// 정규화를 지나 같은 값으로 되읽게). value가 잘못된 UTF-8이거나 XML 1.0이 담을 수 없는
// 글자(NUL, 탭·LF·CR이 아닌 C0 제어 문자, U+FFFE·U+FFFF)를 담으면 InvalidArgument이고 아무것도
// 붙이지 않는다. 할당 실패는 out의 상태(out.Status())에 남는다.
//
// 사용 예:
//   StringBuilder<256> xml(allocator);
//   xml.Append("<source>");
//   if (auto written = AppendXmlText(xml, text); !written) { /* XML에 쓸 수 없는 글자 */ }
//   xml.Append("</source>");
ROCKS_CORE_API Result<void> AppendXmlText(StringBuilderBase& out, StringView value) noexcept;

// 따옴표(`"`)로 감쌀 속성 값을 out에 붙인다(따옴표는 부르는 쪽이 쓴다). AppendXmlText에 더해
// `"`는 `&quot;`, 탭·LF·CR은 `&#9;`·`&#10;`·`&#13;`이다(읽기의 공백 정규화를 지나 같은 값). 오류는
// AppendXmlText와 같다.
ROCKS_CORE_API Result<void> AppendXmlAttribute(StringBuilderBase& out, StringView value) noexcept;

} // namespace rocks
