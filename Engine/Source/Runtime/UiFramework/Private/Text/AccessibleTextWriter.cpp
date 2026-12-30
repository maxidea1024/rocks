#include <UiFramework/Text/AccessibleTextWriter.h>

#include <Core/Math/MathUtility.h>
#include <UiCore/TextInputPositions.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

bool IsSpace(char character) noexcept {
    return character == ' ' || character == '\t';
}

} // namespace

AccessibleTextWriter::AccessibleTextWriter(Allocator& allocator, const AffineTransform2D& render,
                                           AccessibleTextContent& content) noexcept
    : allocator_(allocator), render_(render), content_(content), source_(allocator) {
}

usize AccessibleTextWriter::ByteCount() const noexcept {
    return source_.ByteCount();
}

Result<void> AccessibleTextWriter::BeginLine(Interval<float> vertical) noexcept {
    const float first = render_.Apply({0, vertical.min}).y;
    const float second = render_.Apply({0, vertical.max}).y;
    return content_.lines.TryPushBack(
        {.begin = length_, .top = math::Min(first, second), .bottom = math::Max(first, second)});
}

Result<void> AccessibleTextWriter::AddCharacter(StringView text,
                                                Interval<float> horizontal) noexcept {
    const float first = render_.Apply({horizontal.min, 0}).x;
    const float second = render_.Apply({horizontal.max, 0}).x;
    if (auto added = content_.characters.TryPushBack({.begin = length_,
                                                      .left = math::Min(first, second),
                                                      .right = math::Max(first, second)});
        !added) {
        return added;
    }

    length_ += text_input::Utf16Length(text);
    return source_.TryAppend(text);
}

Result<void> AccessibleTextWriter::MeasureCharacters(const TextLabel& label,
                                                     Array<Interval<float>>& spans) noexcept {
    spans.Clear();
    if (auto sized = spans.TryResize(label.ShapedClusters().Size()); !sized) {
        return sized;
    }

    for (const text::VisualCluster& visual : label.Layout().VisualClusters()) {
        spans[visual.logicalIndex] = {visual.x, visual.x + visual.advance};
    }

    return Result<void>::Success();
}

Result<void> AccessibleTextWriter::AddPendingText(StringView text) noexcept {
    auto points = text.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    if (auto started = BeginLine({}); !started) {
        return started;
    }

    for (auto it = points.Value().begin(); it != points.Value().end();) {
        const usize begin = static_cast<usize>(it.Position() - text.Data());
        const bool newline = *it == U'\n';
        ++it;
        const usize end = static_cast<usize>(it.Position() - text.Data());
        auto added = AddCharacter(text.SliceBytes(begin, end - begin), {});
        if (added && newline) {
            added = BeginLine({});
        }

        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AccessibleTextWriter::AddLabel(const TextLabel& label) noexcept {
    const StringView text = label.GetText();
    if (label.IsTextPending()) {
        return AddPendingText(text);
    }

    const Span<const text::TextCluster> clusters = label.ShapedClusters();
    const Span<const text::TextLine> lines = label.Layout().Lines();
    Array<Interval<float>> spans(allocator_);
    if (auto measured = MeasureCharacters(label, spans); !measured) {
        return measured;
    }

    usize cluster = 0;
    usize begin = 0;
    for (usize row = 0; row < lines.Size(); ++row) {
        const text::TextLine& line = lines[row];
        if (auto started = BeginLine({line.y, line.y + line.height}); !started) {
            return started;
        }

        // 줄을 끝내는 줄바꿈 글자는 그 줄에 든다.
        const usize end = row + 1 < lines.Size() ? lines[row + 1].byteBegin : text.ByteCount();
        const float tail = line.x + (label.IsRightToLeft() ? 0.0f : line.width);
        for (; cluster < clusters.Size() && clusters[cluster].byteEnd <= end; ++cluster) {
            const usize last = clusters[cluster].byteEnd;
            const Interval<float> span =
                clusters[cluster].hardBreak ? Interval<float>{tail, tail} : spans[cluster];
            if (auto added = AddCharacter(text.SliceBytes(begin, last - begin), span); !added) {
                return added;
            }

            begin = last;
        }
    }

    return Result<void>::Success();
}

Result<void> AccessibleTextWriter::WriteWords(TextShaper& shaper) noexcept {
    const StringView source = source_.View();
    Array<usize> breaks(allocator_);
    if (!source.IsEmpty()) {
        if (auto found = shaper.FindWordBoundaries(source, breaks); !found) {
            return found;
        }
    }

    // 화살표로 움직일 때와 같은 자리다: 공백으로 시작하지 않는 단어 경계, 줄의 처음과 끝.
    usize next = 0;
    uint32 position = 0;
    for (usize at = 0; at <= source.ByteCount(); ++at) {
        const bool atEnd = at == source.ByteCount();
        const auto lead = atEnd ? uint8{0} : static_cast<uint8>(source.Data()[at]);
        // UTF-8의 이어지는 byte다.
        if ((lead & 0xC0u) == 0x80u) {
            continue;
        }

        while (next < breaks.Size() && breaks[next] < at) {
            ++next;
        }

        const bool boundary = next < breaks.Size() && breaks[next] == at;
        const bool lineStart = at == 0 || source.Data()[at - 1] == '\n';
        const bool starts =
            lineStart ||
            (!atEnd && (source.Data()[at] == '\n' || (boundary && !IsSpace(source.Data()[at]))));
        if (starts) {
            if (auto added = content_.words.TryPushBack(position); !added) {
                return added;
            }
        }

        // U+10000부터는 UTF-16 두 칸이다.
        position += lead >= 0xF0u ? 2 : 1;
    }

    return Result<void>::Success();
}

Result<void> AccessibleTextWriter::Finish(TextShaper& shaper, usize anchor, usize caret) noexcept {
    const StringView source = source_.View();
    if (content_.lines.IsEmpty() || anchor > source.ByteCount() || caret > source.ByteCount()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    content_.anchor = text_input::ToUtf16Index(source, anchor);
    content_.caret = text_input::ToUtf16Index(source, caret);
    if (auto converted = text_input::AppendUtf16(source, content_.text); !converted) {
        return converted;
    }

    return WriteWords(shaper);
}

} // namespace rocks::ui
