// 지형 파일 형식들이 함께 쓰는 까닭(Docs/Design/Terrain 7.9.5절).
#include <TerrainTools/Files/TerrainFileMessages.h>

#include <Core/Text/Path.h>
#include <Localization/Loc.h>
#include <TerrainTools/Files/TerrainFileSize.h>

namespace rocks {

namespace {

constexpr TextLiteral FileNotFoundText =
    Loc("TerrainTools.File.NotFound", "\"{File}\" was not found.");
constexpr TextLiteral FileReadFailedText =
    Loc("TerrainTools.File.ReadFailed", "\"{File}\" could not be read: {Error}.");
constexpr TextLiteral FileWriteFailedText =
    Loc("TerrainTools.File.WriteFailed", "\"{File}\" could not be written: {Error}.");
constexpr TextLiteral FileNotWritableText =
    Loc("TerrainTools.File.NotWritable", "\"{File}\" is not a kind of file that can be written.");
constexpr TextLiteral FileUnknownFormatText = Loc(
    "TerrainTools.File.UnknownFormat", "\"{File}\" is not a kind of file that can be imported.");
constexpr TextLiteral FileCorruptText =
    Loc("TerrainTools.File.Corrupt", "\"{File}\" is damaged and cannot be read.");
constexpr TextLiteral FileTooLargeText =
    Loc("TerrainTools.File.TooLarge",
        "\"{File}\" is too large. A side can have at most {Limit} pixels.");
constexpr TextLiteral FileOutOfMemoryText =
    Loc("TerrainTools.File.OutOfMemory", "There is not enough memory for the file.");

} // namespace

Text TerrainFileMessages::FileName(StringView path) noexcept {
    const auto name = Path::FileName(path);
    return Text::FromValue(name ? name.Value() : path);
}

TerrainFileReport TerrainFileMessages::WriteFailed(StringView path, ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory
               ? OutOfMemory()
               : TerrainFileReport::Error(error,
                                          FileWriteFailedText.Format(
                                              {{"File", FileName(path)},
                                               {"Error", Text::FromValue(ErrorCodeName(error))}}));
}

TerrainFileReport TerrainFileMessages::UnknownFormat(StringView path) noexcept {
    return TerrainFileReport::Error(ErrorCode::Unsupported,
                                    FileUnknownFormatText.Format({{"File", FileName(path)}}));
}

TerrainFileReport TerrainFileMessages::NotWritable(StringView path) noexcept {
    return TerrainFileReport::Error(ErrorCode::Unsupported,
                                    FileNotWritableText.Format({{"File", FileName(path)}}));
}

TerrainFileReport TerrainFileMessages::NotFound(StringView path) noexcept {
    return TerrainFileReport::Error(ErrorCode::NotFound,
                                    FileNotFoundText.Format({{"File", FileName(path)}}));
}

TerrainFileReport TerrainFileMessages::Corrupt(StringView path) noexcept {
    return TerrainFileReport::Error(ErrorCode::CorruptData,
                                    FileCorruptText.Format({{"File", FileName(path)}}));
}

TerrainFileReport TerrainFileMessages::TooLarge(StringView path) noexcept {
    return TerrainFileReport::Error(
        ErrorCode::CapacityExceeded,
        FileTooLargeText.Format({{"File", FileName(path)}, {"Limit", TerrainFileSize::MaxSide}}));
}

TerrainFileReport TerrainFileMessages::OutOfMemory() noexcept {
    return TerrainFileReport::Error(ErrorCode::OutOfMemory, FileOutOfMemoryText);
}

TerrainFileReport TerrainFileMessages::ReadFailed(StringView path, ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::NotFound:
        return NotFound(path);
    case ErrorCode::CorruptData:
        return Corrupt(path);
    case ErrorCode::CapacityExceeded:
        return TooLarge(path);
    case ErrorCode::OutOfMemory:
        return OutOfMemory();
    default:
        return TerrainFileReport::Error(
            error, FileReadFailedText.Format({{"File", FileName(path)},
                                              {"Error", Text::FromValue(ErrorCodeName(error))}}));
    }
}

} // namespace rocks
