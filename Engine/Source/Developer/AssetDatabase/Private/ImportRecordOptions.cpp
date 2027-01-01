#include <AssetDatabase/ImportRecordOptions.h>

#include "ImportRecordOptionsInternal.h"

#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>
#include <Object/TypeLease.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextJson.h>
#include <Serialization/Record.h>

// Docs/Design/AssetSystem 7.1절 18.
namespace rocks {

Result<void> ReadImportRecordOptions(Allocator& allocator, Span<const uint8> options,
                                     const reflection_text::AssignmentTarget& target,
                                     const reflection_text::TextCodecOptions& codec,
                                     reflection_text::TextDiagnostics& diagnostics) noexcept {
    const TypeLease* const lease = target.StructType();
    if (target.GetKind() != reflection_text::AssignmentTarget::Kind::Value || lease == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reader = RecordReader::Open(allocator, options, lease->Id(), 1, lease->Schema().version);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    // 글 필드가 없거나(NotFound) wire가 String이 아니면 형식 위반이다(InvalidArgument).
    auto field = reader.Value().Find(asset_database_detail::ImportOptionsTextField);
    if (!field && field.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(field.Error());
    }

    if (!field || field.Value().wireType != static_cast<uint32>(WireType::String)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    JsonDocument document(allocator);
    const Span<const uint8> payload = field.Value().payload;
    const JsonError parsed =
        document.Parse(StringView(reinterpret_cast<const char*>(payload.Data()), payload.Size()));
    if (!parsed.Succeeded()) {
        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    auto prepared = reflection_text::ImportJson(document.Root(), target, codec, diagnostics);
    if (!prepared) {
        return Result<void>::Failure(prepared.Error());
    }

    auto published = prepared.Value().Publish();
    return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
}

} // namespace rocks
