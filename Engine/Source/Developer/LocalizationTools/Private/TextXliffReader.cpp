#include "TextXliffReader.h"

#include "TextPoReader.h"
#include "TextXliffFormat.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/Xml.h>
#include <Platform/Fatal.h>
#include <TextCatalog/CatalogFiles.h>

namespace rocks {

namespace {

// 오류 메시지 조립 버퍼의 처음 크기다.
constexpr usize XliffReadMessageBytes = 128;

// 요소 사이 글자가 공백뿐인지다(ASCII 공백 — XML이 받는 공백은 스페이스·탭·LF·CR뿐이고 나머지
// 제어 문자는 Core 읽기가 먼저 거부한다).
bool XliffReadIsBlank(StringView text) noexcept {
    return text.TrimAscii().IsEmpty();
}

// `<group>` 머리의 메타 요소(note 등)인지다.
bool XliffReadIsGroupMeta(const XmlDocument& document, const XmlNode& node) noexcept {
    for (const StringView name : TextXliffGroupMetaElements) {
        if (document.IsElement(node, TextXliffNamespace, name)) {
            return true;
        }
    }

    return false;
}

// 파일 한 번의 읽기다.
class XliffReadParser {
public:
    XliffReadParser(StringView bytes, TextImportFile& out, TextXliffReadError& error) noexcept
        : bytes_(bytes), out_(out), error_(error), document_(out.storage.GetAllocator()) {
    }

    Result<bool> Run() noexcept {
        XmlError xml(out_.storage.GetAllocator());
        auto parsed = TryParseXml(bytes_, document_, xml);
        if (!parsed) {
            return parsed;
        }

        if (!parsed.Value()) {
            return Fail(xml.line, xml.column, xml.message.View());
        }

        const XmlNode& root = document_.nodes[0];
        const XmlAttribute* version =
            document_.FindAttribute(root, StringView(), TextXliffVersionAttribute);
        if (!document_.IsElement(root, TextXliffNamespace, TextXliffRootElement) ||
            version == nullptr || document_.View(version->value) != TextXliffVersion) {
            return Fail(0, 0, "the file is not XLIFF 1.2");
        }

        usize file = IndexNone;
        const usize files = CountChildren(root, TextXliffFileElement, file);
        if (files != 1) {
            StringBuilder<XliffReadMessageBytes> message(out_.storage.GetAllocator());
            message.AppendFormat("the file has {} file elements; Rocks exports one", files);
            return Fail(0, 0, message);
        }

        const XmlNode& fileNode = document_.nodes[file];
        const StringView sourceLanguage =
            AttributeValue(fileNode, StringView(), TextXliffSourceLanguageAttribute);
        if (sourceLanguage.IsEmpty()) {
            return Fail(0, 0, "the file element has no source-language");
        }

        if (sourceLanguage != SourceCultureFolder) {
            StringBuilder<XliffReadMessageBytes> message(out_.storage.GetAllocator());
            message.AppendFormat("the source language is '{}', not {}", sourceLanguage,
                                 SourceCultureFolder);
            return Fail(0, 0, message);
        }

        if (auto checked = CheckFileChildren(fileNode); !checked || !checked.Value()) {
            return checked;
        }

        usize body = IndexNone;
        if (CountChildren(fileNode, TextXliffBodyElement, body) != 1) {
            return Fail(0, 0, "the file element needs one body");
        }

        if (const XmlAttribute* language =
                document_.FindAttribute(fileNode, StringView(), TextXliffTargetLanguageAttribute);
            language != nullptr) {
            out_.hasLanguage = true;
            if (auto appended = AppendValue(document_.View(language->value), out_.language);
                !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }

        if (const XmlAttribute* exportId = document_.FindAttribute(
                fileNode, TextXliffRocksNamespace, TextXliffExportIdAttribute);
            exportId != nullptr) {
            out_.hasExportId = true;
            if (auto appended = AppendValue(document_.View(exportId->value), out_.exportId);
                !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }

        return ReadGroup(body, false);
    }

private:
    // `<file>`의 자식은 XLIFF `header`·`body`와 공백뿐이다(`<body>` 밖 trans-unit을 조용히 버리지
    // 않는다).
    Result<bool> CheckFileChildren(const XmlNode& fileNode) noexcept {
        for (usize child = fileNode.firstChild; child != IndexNone;
             child = document_.nodes[child].nextSibling) {
            const XmlNode& node = document_.nodes[child];
            if (node.kind == XmlNodeKind::Text) {
                if (!XliffReadIsBlank(document_.View(node.value))) {
                    return Fail(node.line, node.column,
                                "the file element has text outside its body");
                }

                continue;
            }

            if (!document_.IsElement(node, TextXliffNamespace, TextXliffHeaderElement) &&
                !document_.IsElement(node, TextXliffNamespace, TextXliffBodyElement)) {
                StringBuilder<XliffReadMessageBytes> message(out_.storage.GetAllocator());
                message.AppendFormat("the file element has an unexpected <{}> element",
                                     document_.View(node.name));
                return Fail(node.line, node.column, message);
            }
        }

        return Result<bool>::Success(true);
    }

    Result<bool> Fail(uint32 line, uint32 column, StringView message) noexcept {
        error_.line = line;
        error_.column = column;
        if (auto assigned = error_.message.TryAssign(message); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    // 조립한 메시지로 Fail한다(조립의 할당 실패는 실패다).
    Result<bool> Fail(uint32 line, uint32 column, const StringBuilderBase& message) noexcept {
        if (auto built = message.Status(); !built) {
            return Result<bool>::Failure(built.Error());
        }

        return Fail(line, column, message.View());
    }

    // element의 XLIFF 네임스페이스 자식 가운데 이름이 name인 것의 수다. last는 마지막 것이다.
    usize CountChildren(const XmlNode& element, StringView name, usize& last) const noexcept {
        usize count = 0;
        for (usize child = element.firstChild; child != IndexNone;
             child = document_.nodes[child].nextSibling) {
            if (document_.IsElement(document_.nodes[child], TextXliffNamespace, name)) {
                last = child;
                ++count;
            }
        }

        return count;
    }

    // 속성 값이다(없으면 빈 값).
    StringView AttributeValue(const XmlNode& element, StringView namespaceUri,
                              StringView name) const noexcept {
        const XmlAttribute* attribute = document_.FindAttribute(element, namespaceUri, name);
        return attribute != nullptr ? document_.View(attribute->value) : StringView();
    }

    Result<void> AppendValue(StringView value, TextImportSpan& span) noexcept {
        span.offset = out_.storage.Size();
        span.length = value.ByteCount();
        return out_.storage.TryAppend(Span<const char>(value.Data(), value.ByteCount()));
    }

    // `<body>`·`<group>`(group이 참)의 자식이다(문서 순). group 안의 메타 요소는 넘어간다.
    Result<bool> ReadGroup(usize element, bool group) noexcept {
        for (usize child = document_.nodes[element].firstChild; child != IndexNone;
             child = document_.nodes[child].nextSibling) {
            const XmlNode& node = document_.nodes[child];
            if (node.kind == XmlNodeKind::Text) {
                if (!XliffReadIsBlank(document_.View(node.value))) {
                    return Fail(node.line, node.column,
                                "<body> has text outside trans-unit elements");
                }

                continue;
            }

            if (document_.IsElement(node, TextXliffNamespace, TextXliffGroupElement)) {
                auto read = ReadGroup(child, true);
                if (!read || !read.Value()) {
                    return read;
                }

                continue;
            }

            if (group && XliffReadIsGroupMeta(document_, node)) {
                continue;
            }

            if (!document_.IsElement(node, TextXliffNamespace, TextXliffUnitElement)) {
                StringBuilder<XliffReadMessageBytes> message(out_.storage.GetAllocator());
                message.AppendFormat("<body> has an unexpected <{}> element",
                                     document_.View(node.name));
                return Fail(node.line, node.column, message);
            }

            if (auto read = ReadUnit(node); !read) {
                return Result<bool>::Failure(read.Error());
            }
        }

        return Result<bool>::Success(true);
    }

    // trans-unit 하나를 항목으로 넣는다.
    Result<void> ReadUnit(const XmlNode& unit) noexcept {
        TextImportEntry entry;
        entry.line = unit.line;
        entry.column = unit.column;
        entry.hasSource = true;
        if (const XmlAttribute* id =
                document_.FindAttribute(unit, StringView(), TextXliffIdAttribute);
            id != nullptr) {
            entry.hasKey = true;
            if (auto appended = AppendValue(document_.View(id->value), entry.key); !appended) {
                return appended;
            }
        }

        if (const XmlAttribute* base =
                document_.FindAttribute(unit, TextXliffRocksNamespace, TextXliffRocksBaseAttribute);
            base != nullptr) {
            if (auto appended = AppendValue(document_.View(base->value), entry.base); !appended) {
                return appended;
            }

            uint64 revision = 0;
            TextAcceptance hash;
            bool hasText = false;
            entry.hasBase = ParseTextPoBase(out_.View(entry.base), revision, hash, hasText);
        }

        usize source = IndexNone;
        usize target = IndexNone;
        const usize sources = CountChildren(unit, TextXliffSourceElement, source);
        const usize targets = CountChildren(unit, TextXliffTargetElement, target);
        if (sources != 1 || targets > 1) {
            entry.problem = TextImportUnitProblem::SourceCount;
        } else {
            usize inlineElement = IndexNone;
            if (auto read = ReadText(source, entry.source, inlineElement); !read) {
                return read;
            }

            if (target != IndexNone) {
                if (auto read = ReadText(target, entry.text, inlineElement); !read) {
                    return read;
                }

                if (const XmlAttribute* state = document_.FindAttribute(
                        document_.nodes[target], StringView(), TextXliffStateAttribute);
                    state != nullptr) {
                    entry.stateGiven = true;
                    if (auto appended = AppendValue(document_.View(state->value), entry.state);
                        !appended) {
                        return appended;
                    }
                }
            }

            if (inlineElement != IndexNone) {
                entry.problem = TextImportUnitProblem::InlineElement;
                if (auto appended = AppendValue(document_.View(document_.nodes[inlineElement].name),
                                                entry.inlineElement);
                    !appended) {
                    return appended;
                }
            }
        }

        return out_.entries.TryPushBack(entry);
    }

    // element 안 글자(자식 글자와 `<mrk>` 안 글자를 문서 순으로 이은 것)를 span에 붙인다. `<mrk>`가
    // 아닌 첫 안쪽 요소는 inlineElement에 둔다(이미 있으면 그대로).
    Result<void> ReadText(usize element, TextImportSpan& span, usize& inlineElement) noexcept {
        span.offset = out_.storage.Size();
        if (auto appended = AppendInline(element, inlineElement); !appended) {
            return appended;
        }

        span.length = out_.storage.Size() - span.offset;
        return Result<void>::Success();
    }

    Result<void> AppendInline(usize element, usize& inlineElement) noexcept {
        for (usize child = document_.nodes[element].firstChild; child != IndexNone;
             child = document_.nodes[child].nextSibling) {
            const XmlNode& node = document_.nodes[child];
            if (node.kind == XmlNodeKind::Text) {
                const StringView value = document_.View(node.value);
                if (auto appended =
                        out_.storage.TryAppend(Span<const char>(value.Data(), value.ByteCount()));
                    !appended) {
                    return appended;
                }

                continue;
            }

            if (document_.IsElement(node, TextXliffNamespace, TextXliffMarkElement)) {
                if (auto appended = AppendInline(child, inlineElement); !appended) {
                    return appended;
                }

                continue;
            }

            if (inlineElement == IndexNone) {
                inlineElement = child;
            }
        }

        return Result<void>::Success();
    }

    StringView bytes_;
    TextImportFile& out_;
    TextXliffReadError& error_;
    XmlDocument document_;
};

} // namespace

Result<bool> ReadTextXliff(StringView bytes, TextImportFile& out,
                           TextXliffReadError& error) noexcept {
    if (!out.entries.IsEmpty() || !out.storage.IsEmpty()) {
        platform::Fatal("ReadTextXliff needs an empty TextImportFile");
    }

    XliffReadParser parser(bytes, out, error);
    return parser.Run();
}

} // namespace rocks
