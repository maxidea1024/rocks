#include <IgnisCore/Preview/BakePreviewEvent.h>

#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ignis {

namespace BakePreviewEvent_cpp {

constexpr StringView TilesSuffix = " tiles";
constexpr StringView VolumeSuffix = " volume";
constexpr StringView InitialPrefix = "0 initial ";
constexpr StringView StoppedText = "0 stopped";

Result<BakePreviewEvent> Failed() noexcept {
    return Result<BakePreviewEvent>::Failure(ErrorCode::InvalidArgument);
}

// 숫자로만 된 글자다. 부호나 0으로 시작하는 두 자리 이상은 받지 않는다.
bool ReadNumber(StringView text, uint32& out) noexcept {
    const bool isPlain = !text.IsEmpty() && text.Data()[0] >= '0' && text.Data()[0] <= '9' &&
                         (text.ByteCount() == 1 || text.Data()[0] != '0');
    auto value = TryParseUInt32(text);
    out = value ? value.Value() : 0;
    return isPlain && static_cast<bool>(value);
}

Result<BakePreviewEvent> ReadFile(StringView text, StringView suffix,
                                  BakePreviewEventKind kind) noexcept {
    BakePreviewEvent out{kind, 0};
    return ReadNumber(text.SliceBytes(0, text.ByteCount() - suffix.ByteCount()), out.number) &&
                   out.number > 0
               ? Result<BakePreviewEvent>::Success(out)
               : Failed();
}

} // namespace BakePreviewEvent_cpp

Result<String> FormatBakePreviewEvent(const BakePreviewEvent& event,
                                      Allocator& allocator) noexcept {
    using namespace BakePreviewEvent_cpp;
    switch (event.kind) {
    case BakePreviewEventKind::Tiles:
        return TryFormat(allocator, "{}{}", event.number, TilesSuffix);
    case BakePreviewEventKind::Volume:
        return TryFormat(allocator, "{}{}", event.number, VolumeSuffix);
    case BakePreviewEventKind::Initial:
        return TryFormat(allocator, "{}{}", InitialPrefix, event.number);
    case BakePreviewEventKind::Stopped:
        break;
    }

    return TryFormat(allocator, "{}", StoppedText);
}

Result<BakePreviewEvent> ParseBakePreviewEvent(StringView text) noexcept {
    using namespace BakePreviewEvent_cpp;
    if (text == StoppedText) {
        return Result<BakePreviewEvent>::Success(
            BakePreviewEvent{BakePreviewEventKind::Stopped, 0});
    }

    if (text.StartsWith(InitialPrefix, StringComparison::CaseSensitive)) {
        BakePreviewEvent out{BakePreviewEventKind::Initial, 0};
        const usize start = InitialPrefix.ByteCount();
        return ReadNumber(text.SliceBytes(start, text.ByteCount() - start), out.number) &&
                       out.number <= 1
                   ? Result<BakePreviewEvent>::Success(out)
                   : Failed();
    }

    if (text.EndsWith(TilesSuffix, StringComparison::CaseSensitive)) {
        return ReadFile(text, TilesSuffix, BakePreviewEventKind::Tiles);
    }

    return text.EndsWith(VolumeSuffix, StringComparison::CaseSensitive)
               ? ReadFile(text, VolumeSuffix, BakePreviewEventKind::Volume)
               : Failed();
}

} // namespace rocks::ignis
