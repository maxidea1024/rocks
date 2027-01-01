#include <PlumeSchema/PlumeCollectionReads.h>

#include <Core/Algorithms.h>
#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.generated.h>
#include <PlumeSchema/PlumeCustomCodeNodeProperties.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumeGraphPin.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.h>

namespace rocks {

namespace {

// 컬렉션 읽기 첫 마디다(ASCII 대소문자 무시로 비교 — 12.11.8절).
constexpr StringView CollectionReadHead = "NPC.";

bool CollectionReadIdentifierByte(char value) noexcept {
    return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
           (value >= '0' && value <= '9') || value == '_';
}

char CollectionReadLower(char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

// text[at..]가 첫 마디 "NPC."(대소문자 무시)인가.
bool CollectionReadHeadAt(StringView text, usize at) noexcept {
    if (text.ByteCount() - at < CollectionReadHead.ByteCount()) {
        return false;
    }

    for (usize index = 0; index < CollectionReadHead.ByteCount(); ++index) {
        if (CollectionReadLower(text.Data()[at + index]) !=
            CollectionReadLower(CollectionReadHead.Data()[index])) {
            return false;
        }
    }

    return true;
}

// namespace를 ASCII 소문자로 out에 더한다(이미 있으면 더하지 않는다).
Result<void> CollectionReadAddSpace(StringView space, Allocator& allocator,
                                    Array<String>& out) noexcept {
    String lowered(allocator);
    if (!lowered.TryReserve(space.ByteCount())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < space.ByteCount(); ++index) {
        const char lower = CollectionReadLower(space.Data()[index]);
        if (!lowered.TryAppend(StringView(&lower, 1))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const String& earlier : out) {
        if (earlier.View() == lowered.View()) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(Move(lowered)) ? Result<void>::Success()
                                          : Result<void>::Failure(ErrorCode::OutOfMemory);
}

// 핀 struct 배열 필드 field의 핀 이름을 모은다(필드가 없으면 아무 일도 없다).
Result<void> CollectionReadPins(nodegraph::NodePropertyReader& reader, StringView field,
                                Allocator& allocator, Array<String>& out) noexcept {
    auto list = reader.OpenStructArray(field, GeneratedType<PlumeGraphPin>::Schema());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    for (usize index = 0; index < list.Value().Count(); ++index) {
        auto pin = list.Value().Element(index);
        if (!pin) {
            return Result<void>::Failure(pin.Error());
        }

        auto name = pin.Value().ReadText("name");
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto added = AddPlumeCollectionRead(name.Value(), allocator, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 코드 원문의 "NPC.<namespace>." 낱말을 모은다(앞이 낱말·'.' 글자가 아닌 자리에서 시작 — 주석 안
// 글도 모은다).
Result<void> CollectionReadCode(StringView code, Allocator& allocator,
                                Array<String>& out) noexcept {
    for (usize at = 0; at < code.ByteCount(); ++at) {
        const bool boundary = at == 0 || (!CollectionReadIdentifierByte(code.Data()[at - 1]) &&
                                          code.Data()[at - 1] != '.');
        if (!boundary || !CollectionReadHeadAt(code, at)) {
            continue;
        }

        const usize start = at + CollectionReadHead.ByteCount();
        usize end = start;
        while (end < code.ByteCount() && CollectionReadIdentifierByte(code.Data()[end])) {
            ++end;
        }

        if (end > start && end < code.ByteCount() && code.Data()[end] == '.') {
            if (auto added =
                    CollectionReadAddSpace(code.SliceBytes(start, end - start), allocator, out);
                !added) {
                return added;
            }
        }

        at = end;
    }

    return Result<void>::Success();
}

// schema Record면 reader를 열고 참, 다른 schema면 거짓이다. 오류: Record 손상·할당 실패.
Result<bool> CollectionReadOpen(Allocator& allocator, Span<const uint8> bytes,
                                const TypeSchema& schema,
                                Optional<nodegraph::NodePropertyReader>& out) noexcept {
    auto reader = nodegraph::NodePropertyReader::Open(allocator, bytes, schema);
    if (!reader) {
        if (reader.Error() == ErrorCode::TypeMismatch) {
            return Result<bool>::Success(false);
        }

        return Result<bool>::Failure(reader.Error());
    }

    out.Emplace(Move(reader.Value()));
    return Result<bool>::Success(true);
}

} // namespace

Result<void> AddPlumeCollectionSpace(StringView space, Allocator& allocator,
                                     Array<String>& out) noexcept {
    return CollectionReadAddSpace(space, allocator, out);
}

Result<void> AddPlumeCollectionRead(StringView text, Allocator& allocator,
                                    Array<String>& out) noexcept {
    if (!CollectionReadHeadAt(text, 0)) {
        return Result<void>::Success();
    }

    const usize start = CollectionReadHead.ByteCount();
    usize end = start;
    while (end < text.ByteCount() && text.Data()[end] != '.') {
        ++end;
    }

    if (end == start || end >= text.ByteCount()) {
        return Result<void>::Success();
    }

    return CollectionReadAddSpace(text.SliceBytes(start, end - start), allocator, out);
}

Result<void> CollectPlumeCollectionReads(const nodegraph::GraphDocument& document,
                                         Allocator& allocator, Array<String>& out) noexcept {
    const TypeSchema& pinList = GeneratedType<PlumePinListProperties>::Schema();
    const TypeSchema& code = GeneratedType<PlumeCustomCodeNodeProperties>::Schema();
    const TypeSchema& input = GeneratedType<PlumeInputNodeProperties>::Schema();
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const Span<const uint8> bytes = node.properties.bytes.View();
            if (bytes.IsEmpty()) {
                continue;
            }

            Optional<nodegraph::NodePropertyReader> reader;
            auto opened = CollectionReadOpen(allocator, bytes, pinList, reader);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            if (opened.Value()) {
                if (auto pins = CollectionReadPins(*reader, "inputs", allocator, out); !pins) {
                    return pins;
                }

                if (auto pins = CollectionReadPins(*reader, "outputs", allocator, out); !pins) {
                    return pins;
                }

                continue;
            }

            opened = CollectionReadOpen(allocator, bytes, code, reader);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            if (opened.Value()) {
                if (auto pins = CollectionReadPins(*reader, "inputs", allocator, out); !pins) {
                    return pins;
                }

                if (auto pins = CollectionReadPins(*reader, "outputs", allocator, out); !pins) {
                    return pins;
                }

                auto text = reader->ReadText("code");
                if (!text) {
                    return Result<void>::Failure(text.Error());
                }

                if (auto read = CollectionReadCode(text.Value(), allocator, out); !read) {
                    return read;
                }

                continue;
            }

            opened = CollectionReadOpen(allocator, bytes, input, reader);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            if (opened.Value()) {
                auto name = reader->ReadText("name");
                if (!name) {
                    return Result<void>::Failure(name.Error());
                }

                if (auto added = AddPlumeCollectionRead(name.Value(), allocator, out); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

void SortPlumeCollectionReads(Array<String>& out) noexcept {
    algo::Sort(out.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
}

} // namespace rocks
