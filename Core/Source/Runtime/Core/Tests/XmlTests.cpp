#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Xml.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

// XML 읽기·쓰기 시험이다(Core/Text/Xml.h, Docs/Design/Localization 7.7절 "Core XML"): 선언·BOM,
// 요소·속성·자식 순서, 네임스페이스 범위·다시 묶기·`xml` 접두, 엔티티·문자 참조, CDATA·주석·처리
// 명령과 글자 잇기, 줄 끝·속성 공백 정규화, 자리, 문법 오류마다 행·열, 할당 실패 때 빈 문서,
// 이스케이프 쓰기와 되읽기.
using namespace rocks;

namespace xml_tests_file {

namespace {

constexpr usize DumpBytes = 1024;

// 깊이 시험의 시작 태그 `<a>` byte 수다.
constexpr usize OpenTagBytes = 3;

// 할당 실패 시험의 시도 상한(문서 하나의 할당 수보다 넉넉히)이다.
constexpr uint64 MaxAllocationAttempts = 64;

// 메시지 자르기 시험: 엔티티 이름 길이와 메시지에 남는 원문 byte(XmlError 주석의 64)다.
constexpr usize EchoTestNameBytes = 100;
constexpr usize EchoedBytes = 64;

// 노드를 `{uri}local[{uri}local=value;…](자식)`·`'글자'` 꼴로 펼친다.
void Dump(const XmlDocument& document, usize index, StringBuilderBase& out) {
    const XmlNode& node = document.nodes[index];
    if (node.kind == XmlNodeKind::Text) {
        out.Append("'").Append(document.View(node.value)).Append("'");
        return;
    }

    out.Append("{")
        .Append(document.View(node.namespaceUri))
        .Append("}")
        .Append(document.View(node.localName))
        .Append("[");
    for (usize at = 0; at < node.attributeCount; ++at) {
        const XmlAttribute& attribute = document.attributes[node.firstAttribute + at];
        out.Append(at == 0 ? "" : ";")
            .Append("{")
            .Append(document.View(attribute.namespaceUri))
            .Append("}")
            .Append(document.View(attribute.localName))
            .Append("=")
            .Append(document.View(attribute.value));
    }

    out.Append("](");
    for (usize child = node.firstChild; child != IndexNone;
         child = document.nodes[child].nextSibling) {
        Dump(document, child, out);
    }

    out.Append(")");
}

struct ParsedCase {
    const char* name;
    StringView text;
    StringView dump;
};

struct ErrorCase {
    const char* name;
    StringView text;
    uint32 line;
    uint32 column;
    StringView message;
};

// text를 읽어 펼친 꼴이 dump인지 본다.
bool ParsesTo(const ParsedCase& test) {
    SystemAllocator allocator;
    XmlDocument document(allocator);
    XmlError error(allocator);
    auto read = TryParseXml(test.text, document, error);
    if (!read || !read.Value()) {
        printf("  %s: error %u:%u %.*s\n", test.name, error.line, error.column,
               int(error.message.View().ByteCount()), error.message.View().Data());
        return false;
    }

    StringBuilder<DumpBytes> dumped(allocator);
    Dump(document, 0, dumped);
    if (dumped.View() != test.dump) {
        printf("  %s: %.*s\n", test.name, int(dumped.View().ByteCount()), dumped.View().Data());
        return false;
    }

    return true;
}

// text가 그 자리·메시지의 오류이고 문서가 비었는지 본다.
bool FailsWith(const ErrorCase& test) {
    SystemAllocator allocator;
    XmlDocument document(allocator);
    XmlError error(allocator);
    auto read = TryParseXml(test.text, document, error);
    if (!read || read.Value()) {
        printf("  %s: no syntax error\n", test.name);
        return false;
    }

    const bool same = error.line == test.line && error.column == test.column &&
                      error.message.View() == test.message && document.nodes.IsEmpty() &&
                      document.attributes.IsEmpty() && document.storage.IsEmpty();
    if (!same) {
        printf("  %s: %u:%u %.*s\n", test.name, error.line, error.column,
               int(error.message.View().ByteCount()), error.message.View().Data());
    }

    return same;
}

constexpr char NulText[] = "<a>x\0</a>";

} // namespace

// 읽기 양성: 선언·BOM, 속성·자식 순서, 네임스페이스, 엔티티·참조, CDATA·주석·처리 명령 잇기,
// 줄 끝, 속성 공백, 공백 글자 노드, 작은따옴표, 루트 뒤 주석·처리 명령.
TEST(Xml_ReadsDocuments) {
    const ParsedCase cases[] = {
        {"declaration",
         "<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"yes\"?>\n<a x=\"1\"><b/>t</a>",
         "{}a[{}x=1]({}b[]()'t')"},
        {"bom", "\xEF\xBB\xBF<a/>", "{}a[]()"},
        {"namespaces",
         "<r xmlns=\"urn:d\" xmlns:p=\"urn:p\"><p:c p:at=\"1\" at=\"2\"/><d xmlns=\"\"><e/></d>"
         "<p:f xmlns:p=\"urn:q\"/><g/></r>",
         "{urn:d}r[]({urn:p}c[{urn:p}at=1;{}at=2](){}d[]({}e[]()){urn:q}f[](){urn:d}g[]())"},
        {"xmlPrefix", "<a xml:space=\"preserve\"/>",
         "{}a[{http://www.w3.org/XML/1998/namespace}space=preserve]()"},
        {"references", "<a>&lt;&gt;&amp;&apos;&quot;&#65;&#x42;&#xAC00;한</a>",
         "{}a[]('<>&'\"AB가한')"},
        {"cdataAndComments", "<a>x<![CDATA[<y>&]]>z<!-- c -->w<?pi data?>v</a>",
         "{}a[]('x<y>&zwv')"},
        {"lineEnds", "<a>1\r\n2\r3&#13;4</a>", "{}a[]('1\n2\n3\r4')"},
        {"attributeSpaces", "<a v=\"x\ty\r\nz\rq&#9;&#10;w\"/>", "{}a[{}v=x y z q\t\nw]()"},
        {"spaceText", "<a> <b/>\n</a>", "{}a[](' '{}b[]()'\n')"},
        {"singleQuotes", "<a v='\"q\"' w = \"1\" />", "{}a[{}v=\"q\";{}w=1]()"},
        {"afterRoot", "<a/>\n<!-- c -->\n<?pi x?>\n", "{}a[]()"},
        {"emptyCdata", "<a><![CDATA[]]></a>", "{}a[]('')"},
        {"cdataLineEnds", "<a><![CDATA[1\r\n2\r3]]></a>", "{}a[]('1\n2\n3')"},
        {"lowerHex", "<a>&#xac00;</a>", "{}a[]('가')"},
        {"declarationAfterUse", "<a p:x=\"1\" xmlns:p=\"u\"/>", "{}a[{u}x=1]()"},
        {"xmlPrefixDeclared",
         "<a xmlns:xml=\"http://www.w3.org/XML/1998/namespace\" xml:lang=\"ko\"/>",
         "{}a[{http://www.w3.org/XML/1998/namespace}lang=ko]()"},
    };
    usize failures = 0;
    for (const ParsedCase& test : cases) {
        failures += ParsesTo(test) ? 0 : 1;
    }

    CHECK(failures == 0);
}

// 자리: 요소는 `<`, 속성은 이름, 글자는 첫 byte(CRLF·CR은 줄 끝 하나, BOM 뒤부터).
TEST(Xml_Positions) {
    SystemAllocator allocator;
    XmlDocument document(allocator);
    XmlError error(allocator);
    REQUIRE(TryParseXml("\xEF\xBB\xBF<r>\n  <c a=\"1\"/>\r\n  <d>x</d>\r<e/></r>", document, error)
                .Value());
    const XmlNode& root = document.nodes[0];
    CHECK(root.line == 1 && root.column == 1);
    usize element = IndexNone;
    usize found = 0;
    for (usize child = root.firstChild; child != IndexNone;
         child = document.nodes[child].nextSibling) {
        const XmlNode& node = document.nodes[child];
        if (node.kind != XmlNodeKind::Element) {
            continue;
        }

        ++found;
        element = child;
        if (document.View(node.localName) == "c") {
            CHECK(node.line == 2 && node.column == 3);
            const XmlAttribute* attribute = document.FindAttribute(node, StringView(), "a");
            REQUIRE(attribute != nullptr);
            CHECK(attribute->line == 2 && attribute->column == 6);
            CHECK(document.FindAttribute(node, "urn:x", "a") == nullptr);
        } else if (document.View(node.localName) == "d") {
            CHECK(node.line == 3 && node.column == 3);
            const XmlNode& text = document.nodes[node.firstChild];
            CHECK(text.kind == XmlNodeKind::Text && text.line == 3 && text.column == 6);
            CHECK(text.parent == child);
        } else {
            CHECK(node.line == 4 && node.column == 1);
            CHECK(document.IsElement(node, StringView(), "e"));
            CHECK(!document.IsElement(node, "urn:x", "e"));
        }
    }

    CHECK(found == 3 && element != IndexNone);

    // CDATA로 시작하는 글자는 `<![CDATA[` 뒤, 참조로 시작하는 글자는 `&` 자리다.
    XmlDocument starts(allocator);
    XmlError startsError(allocator);
    REQUIRE(
        TryParseXml("<p>\r\n<q><![CDATA[x]]></q><r>&amp;</r></p>", starts, startsError).Value());
    const XmlNode& space = starts.nodes[starts.nodes[0].firstChild];
    const XmlNode& q = starts.nodes[space.nextSibling];
    const XmlNode& r = starts.nodes[q.nextSibling];
    const XmlNode& cdata = starts.nodes[q.firstChild];
    const XmlNode& reference = starts.nodes[r.firstChild];
    CHECK(cdata.line == 2 && cdata.column == 13);
    CHECK(reference.line == 2 && reference.column == 24);
}

// 읽기 음성: 오류마다 자리·메시지이고 문서는 빈다.
TEST(Xml_SyntaxErrors) {
    const ErrorCase cases[] = {
        {"notUtf8", "<a>\xC3(</a>", 1, 4, "the text is not UTF-8"},
        {"nul", StringView(NulText, sizeof(NulText) - 1), 1, 5,
         "the text has a character that XML does not allow"},
        {"control", "<a>\n\x01</a>", 2, 1, "the text has a character that XML does not allow"},
        {"notChar", "<a>\xEF\xBF\xBF</a>", 1, 4,
         "the text has a character that XML does not allow"},
        {"lateDeclaration", "\n<?xml version=\"1.0\"?><a/>", 2, 1,
         "the XML declaration must be at the start of the document"},
        {"version", "<?xml version=\"1.1\"?><a/>", 1, 7,
         "the XML declaration has the version '1.1', not 1.0"},
        {"encoding", "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?><a/>", 1, 21,
         "the XML declaration has the encoding 'ISO-8859-1'; the file must be UTF-8"},
        {"noVersion", "<?xml encoding=\"UTF-8\"?><a/>", 1, 7,
         "the XML declaration has an unexpected 'encoding'"},
        {"emptyDeclaration", "<?xml?><a/>", 1, 1, "the XML declaration needs a version"},
        {"doctype", "<!DOCTYPE a [<!ENTITY x \"y\">]><a>&x;</a>", 1, 1,
         "a DOCTYPE is not supported"},
        {"innerDoctype", "<a><!DOCTYPE a></a>", 1, 4, "a DOCTYPE is not supported"},
        {"commentDashes", "<a><!-- a -- b --></a>", 1, 11, "a comment cannot contain '--'"},
        {"commentOpen", "<a><!-- a", 1, 4, "the comment is not closed"},
        {"entity", "<a>&nbsp;</a>", 1, 4, "the reference '&nbsp;' is not supported"},
        {"zeroReference", "<a>&#0;</a>", 1, 4,
         "the reference '&#0;' is not a character XML allows"},
        {"surrogateReference", "<a v=\"&#xD800;\"/>", 1, 7,
         "the reference '&#xD800;' is not a character XML allows"},
        {"hugeReference", "<a>&#99999999999;</a>", 1, 4,
         "the reference '&#99999999999;' is not a character XML allows"},
        {"bareAmpersand", "<a>a & b</a>", 1, 6, "the '&' does not start a reference (write &amp;)"},
        {"cdataEnd", "<a>x]]>y</a>", 1, 5, "']]>' cannot appear in text"},
        {"cdataOpen", "<a><![CDATA[x</a>", 1, 4, "the CDATA section is not closed"},
        {"lessInAttribute", "<a v=\"<\"/>", 1, 7, "the attribute value has '<'"},
        {"unquoted", "<a v=1/>", 1, 6, "the attribute value needs quotes"},
        {"attributeOpen", "<a v=\"1/>", 1, 6, "the attribute value is not closed"},
        {"noSpace", "<a x=\"1\"y=\"2\"/>", 1, 9, "a space is expected before the attribute"},
        {"duplicate", "<a x=\"1\" x=\"2\"/>", 1, 10, "the attribute x appears twice"},
        {"duplicateUri", "<a xmlns:p=\"u\" xmlns:q=\"u\" p:x=\"1\" q:x=\"2\"/>", 1, 36,
         "the attribute q:x appears twice"},
        {"duplicateDeclaration", "<a xmlns:p=\"u\" xmlns:p=\"v\"/>", 1, 16,
         "the attribute xmlns:p appears twice"},
        {"undeclared", "<p:a/>", 1, 2, "the prefix 'p' is not declared"},
        {"undeclaredAttribute", "<a p:x=\"1\"/>", 1, 4, "the prefix 'p' is not declared"},
        {"undeclare", "<a xmlns:p=\"\"/>", 1, 4, "the prefix 'p' cannot be undeclared"},
        {"twoColons", "<a:b:c/>", 1, 2, "the name 'a:b:c' is not a namespace name"},
        {"mismatch", "<a><b></a>", 1, 7, "the end tag </a> does not match <b>"},
        {"notClosed", "<a>\n<b>", 2, 1, "the element <b> is not closed"},
        {"startTagOpen", "<a x=\"1\"", 1, 1, "the start tag <a> is not closed"},
        {"twoRoots", "<a/><b/>", 1, 5, "the document has more than one root element"},
        {"textBefore", "x<a/>", 1, 1, "the document has text outside the root element"},
        {"textAfter", "<a/>x", 1, 5, "the document has text outside the root element"},
        {"noRoot", "<!-- only -->", 1, 14, "the document has no root element"},
        {"empty", "", 1, 1, "the document has no root element"},
        {"piOpen", "<a><?pi x</a>", 1, 4, "the processing instruction is not closed"},
        {"xmlPrefixOther", "<a xmlns:xml=\"urn:x\"/>", 1, 4,
         "the prefix 'xml' cannot be bound to another namespace"},
        {"xmlUriPrefix", "<a xmlns:p=\"http://www.w3.org/XML/1998/namespace\"/>", 1, 4,
         "the namespace 'http://www.w3.org/XML/1998/namespace' is reserved"},
        {"xmlnsUriDefault", "<a xmlns=\"http://www.w3.org/2000/xmlns/\"/>", 1, 4,
         "the namespace 'http://www.w3.org/2000/xmlns/' is reserved"},
        {"xmlnsPrefix", "<a xmlns:xmlns=\"urn:x\"/>", 1, 4,
         "the prefix 'xmlns' cannot be declared"},
        {"upperDeclaration", "<?XML version=\"1.0\"?><a/>", 1, 3,
         "the processing instruction name 'XML' is reserved"},
        {"piNameEnd", "<a><?pi#x?></a>", 1, 8,
         "the processing instruction name needs a space after it"},
        {"piNoName", "<a><? ?></a>", 1, 6, "a processing instruction needs a name"},
        {"commentTripleDash", "<a><!-- x ---></a>", 1, 11, "a comment cannot contain '--'"},
        {"upperHexMark", "<a>&#X41;</a>", 1, 4, "the '&' does not start a reference (write &amp;)"},
        {"emptyHex", "<a>&#x;</a>", 1, 4, "the reference '&#x;' is not a character XML allows"},
        {"emptyDecimal", "<a>&#;</a>", 1, 4, "the reference '&#;' is not a character XML allows"},
        {"unterminatedEntity", "<a v=\"&lt\"/>", 1, 7,
         "the '&' does not start a reference (write &amp;)"},
        {"endTagCut", "<a></a", 1, 4, "the end tag is not well formed"},
        {"declarationOrder", "<?xml version=\"1.0\" standalone=\"yes\" encoding=\"UTF-8\"?><a/>", 1,
         38, "the XML declaration has an unexpected 'encoding'"},
        {"versionTwice", "<?xml version=\"1.0\" version=\"1.0\"?><a/>", 1, 21,
         "the XML declaration has an unexpected 'version'"},
        {"declarationSpace", "<?xml version=\"1.0\"encoding=\"UTF-8\"?><a/>", 1, 20,
         "the XML declaration has unexpected text"},
        {"standalone", "<?xml version=\"1.0\" standalone=\"maybe\"?><a/>", 1, 21,
         "the XML declaration has the standalone 'maybe'"},
        {"cutUtf8Tail", "<a/>\xE3\x81", 1, 5, "the text is not UTF-8"},
        {"strayEndTag", "</a>", 1, 1, "the document has an end tag outside the root element"},
        {"cdataOutside", "<a/><![CDATA[x]]>", 1, 5,
         "the document has a CDATA section outside the root element"},
        {"afterCrLfAndBom", "\xEF\xBB\xBF<a>\r\n<b></a>", 2, 4,
         "the end tag </a> does not match <b>"},
    };
    usize failures = 0;
    for (const ErrorCase& test : cases) {
        failures += FailsWith(test) ? 0 : 1;
    }

    CHECK(failures == 0);
}

// 깊이 상한: MaxXmlDepth까지는 읽고, 하나 더 깊으면 그 `<` 자리 오류다.
TEST(Xml_DepthLimit) {
    SystemAllocator allocator;
    for (usize depth = MaxXmlDepth; depth <= MaxXmlDepth + 1; ++depth) {
        StringBuilder<DumpBytes> text(allocator);
        for (usize level = 0; level < depth; ++level) {
            text.Append("<a>");
        }

        for (usize level = 0; level < depth; ++level) {
            text.Append("</a>");
        }

        REQUIRE(text.Status());
        XmlDocument document(allocator);
        XmlError error(allocator);
        auto read = TryParseXml(text.View(), document, error);
        REQUIRE(read);
        if (depth == MaxXmlDepth) {
            CHECK(read.Value() && document.nodes.Size() == MaxXmlDepth);
        } else {
            CHECK(!read.Value());
            CHECK(error.line == 1 && error.column == MaxXmlDepth * OpenTagBytes + 1);
            CHECK(error.message.View() == "the elements are nested too deeply");
        }
    }
}

// 속성 수·네임스페이스 선언 수 상한과 메시지의 원문 값 자르기(64 byte 뒤 `...`).
TEST(Xml_Limits) {
    SystemAllocator allocator;
    StringBuilder<DumpBytes> attributes(allocator);
    attributes.Append("<a");
    usize lastAt = 0;
    for (usize index = 0; index <= MaxXmlAttributes; ++index) {
        attributes.Append(" ");
        lastAt = attributes.View().ByteCount();
        attributes.AppendFormat("a{}=\"\"", index);
    }

    attributes.Append("/>");
    REQUIRE(attributes.Status());
    XmlDocument tooMany(allocator);
    XmlError tooManyError(allocator);
    CHECK(!TryParseXml(attributes.View(), tooMany, tooManyError).Value());
    CHECK(tooManyError.column == lastAt + 1);
    CHECK(tooManyError.message.View() == "the element has too many attributes");

    StringBuilder<DumpBytes> bindings(allocator);
    usize bindingAt = 0;
    for (usize index = 0; index <= MaxXmlNamespaceBindings; ++index) {
        bindings.Append("<e ");
        bindingAt = bindings.View().ByteCount();
        bindings.AppendFormat("xmlns:p{}=\"u\">", index);
    }

    REQUIRE(bindings.Status());
    XmlDocument deep(allocator);
    XmlError deepError(allocator);
    CHECK(!TryParseXml(bindings.View(), deep, deepError).Value());
    CHECK(deepError.column == bindingAt + 1);
    CHECK(deepError.message.View() == "the elements declare too many namespaces");

    StringBuilder<DumpBytes> longName(allocator);
    longName.Append("<a>&");
    REQUIRE(longName.TryAppendRepeated('n', EchoTestNameBytes));
    longName.Append(";</a>");
    REQUIRE(longName.Status());
    XmlDocument echoed(allocator);
    XmlError echoError(allocator);
    CHECK(!TryParseXml(longName.View(), echoed, echoError).Value());
    StringBuilder<DumpBytes> expected(allocator);
    expected.Append("the reference '&");
    REQUIRE(expected.TryAppendRepeated('n', EchoedBytes - 1));
    expected.Append("...' is not supported");
    REQUIRE(expected.Status());
    CHECK(echoError.message.View() == expected.View());
}

// 할당 실패: 시도마다 실패가 OutOfMemory이고 문서는 빈다. 실패가 없으면 같은 결과다.
TEST(Xml_AllocationFailure) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    const StringView text = "<r xmlns:p=\"urn:p\"><p:c p:at=\"1\">x&amp;y<![CDATA[z]]></p:c>"
                            "<d v=\"&#10;\"/></r>";
    usize sawFailure = 0;
    bool succeeded = false;
    for (uint64 attempt = 1; attempt <= MaxAllocationAttempts; ++attempt) {
        XmlDocument document(failing);
        XmlError error(allocator);
        failing.FailOnAttempt(attempt);
        auto read = TryParseXml(text, document, error);
        failing.DisableFailure();
        if (!read) {
            ++sawFailure;
            CHECK(read.Error() == ErrorCode::OutOfMemory);
            CHECK(document.nodes.IsEmpty() && document.attributes.IsEmpty() &&
                  document.storage.IsEmpty());
            continue;
        }

        REQUIRE(read.Value());
        StringBuilder<DumpBytes> dumped(allocator);
        Dump(document, 0, dumped);
        CHECK(dumped.View() == "{}r[]({urn:p}c[{urn:p}at=1]('x&yz'){}d[{}v=\n]())");
        succeeded = true;
        break;
    }

    CHECK(sawFailure > 0);
    CHECK(succeeded);
}

// 쓰기: 글자·속성 이스케이프 표, 읽기로 같은 값, 쓸 수 없는 글자는 InvalidArgument이고 붙이지
// 않는다.
TEST(Xml_AppendRoundTrip) {
    SystemAllocator allocator;
    const StringView value = "a&b<c>d\re\nf\t\"'g\r\n한";
    StringBuilder<DumpBytes> text(allocator);
    REQUIRE(AppendXmlText(text, value));
    CHECK(text.View() == "a&amp;b&lt;c&gt;d&#13;e\nf\t\"'g&#13;\n한");
    StringBuilder<DumpBytes> attribute(allocator);
    REQUIRE(AppendXmlAttribute(attribute, value));
    CHECK(attribute.View() == "a&amp;b&lt;c&gt;d&#13;e&#10;f&#9;&quot;'g&#13;&#10;한");

    StringBuilder<DumpBytes> xml(allocator);
    xml.Append("<a v=\"").Append(attribute.View()).Append("\">").Append(text.View()).Append("</a>");
    REQUIRE(xml.Status());
    XmlDocument document(allocator);
    XmlError error(allocator);
    REQUIRE(TryParseXml(xml.View(), document, error).Value());
    const XmlNode& root = document.nodes[0];
    CHECK(document.View(document.attributes[root.firstAttribute].value) == value);
    CHECK(document.View(document.nodes[root.firstChild].value) == value);

    const StringView rejected[] = {"x\x01", "\xC3", "\xEF\xBF\xBE", StringView("a\0b", 3)};
    for (const StringView bad : rejected) {
        StringBuilder<DumpBytes> out(allocator);
        out.Append("keep");
        auto written = AppendXmlText(out, bad);
        CHECK(!written && written.Error() == ErrorCode::InvalidArgument);
        auto quoted = AppendXmlAttribute(out, bad);
        CHECK(!quoted && quoted.Error() == ErrorCode::InvalidArgument);
        CHECK(out.View() == "keep");
    }
}

} // namespace xml_tests_file
