#include "FontEntryNames.h"
#include "FontToolsLog.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Font/Font.generated.h>
#include <Font/FontFace.generated.h>
#include <Font/FontFaceImportOptions.generated.h>
#include <FontTools/FontFaceImporter.h>
#include <Object/ObjectRegistry.h>
#include <TextLayout/FontFileInfo.h>

namespace rocks {

namespace {

constexpr Guid FontFaceImporterId{0x7c1f64a2d93b4e58ull, 0xb0e75a1c8f2643d9ull};
constexpr StringView FontFaceExtensions[] = {"ttf", "ttc", "otf", "otc"};

// path가 확장자 extension(소문자)으로 끝나는지다. ASCII 대소문자를 무시한다.
bool HasExtension(StringView path, StringView extension) noexcept {
    if (path.ByteCount() <= extension.ByteCount()) {
        return false;
    }

    const usize start = path.ByteCount() - extension.ByteCount();
    for (usize index = 0; index < extension.ByteCount(); ++index) {
        const char letter = path.Data()[start + index];
        const char lower =
            letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
        if (lower != extension.Data()[index]) {
            return false;
        }
    }

    return path.Data()[start - 1] == '.';
}

// 확장자가 내용과 어긋나는지다. OpenType 규격은 otf에 TrueType 윤곽도 허용하고, CFF collection은
// ttc로도 널리 쓴다(Noto Sans CJK). 그래서 단일과 collection이 뒤바뀌었거나 ttf에 CFF가 든 때만
// 어긋난 것이다.
bool MismatchesExtension(StringView path, text::FontFileKind kind) noexcept {
    const bool trueType = HasExtension(path, "ttf");
    if (trueType || HasExtension(path, "otf")) {
        return text::IsFontCollection(kind) || (trueType && kind == text::FontFileKind::OpenType);
    }

    return (HasExtension(path, "ttc") || HasExtension(path, "otc")) &&
           !text::IsFontCollection(kind);
}

// 파일을 검사하고 하위 face의 정보를 faces에 둔다. 실패의 진단까지 남긴다.
Result<void> CheckFontFile(AssetImportContext& context, const AssetImportSource& source,
                           text::FontFileInspector inspector,
                           Array<text::FontFaceInfo>& faces) noexcept {
    auto file = text::ReadFontFileInfo(source.bytes);
    if (!file) {
        const bool unsupported = file.Error() == ErrorCode::Unsupported;
        Log::Error(LogFontTools, "'{Path}' cannot be imported: {Reason}", source.path,
                   unsupported ? "it is not a TrueType or OpenType font file"
                               : "the font file is truncated or corrupt");
        return context.Fail(unsupported ? AssetDiagnosticCode::UnsupportedSourceFormat
                                        : AssetDiagnosticCode::InvalidSource,
                            file.Error());
    }

    if (auto inspected = inspector(context.Registry().ObjectAllocator(), source.bytes, faces);
        !inspected) {
        if (inspected.Error() != ErrorCode::CorruptData) {
            return inspected;
        }

        Log::Error(LogFontTools, "'{Path}' cannot be imported: sub-face {Index} cannot be used",
                   source.path, faces.Size());
        return context.Fail(AssetDiagnosticCode::InvalidSource, inspected.Error(), faces.Size());
    }

    if (faces.Size() != file.Value().faceCount) {
        Log::Error(LogFontTools,
                   "'{Path}' cannot be imported: it declares {Declared} sub-faces but {Opened} "
                   "can be opened",
                   source.path, file.Value().faceCount, faces.Size());
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData,
                            faces.Size());
    }

    if (MismatchesExtension(source.path, file.Value().kind)) {
        if (auto warned = context.Warn(AssetDiagnosticCode::FontExtensionMismatch,
                                       static_cast<uint64>(file.Value().kind));
            !warned) {
            return warned;
        }
    }

    for (usize index = 0; index < faces.Size(); ++index) {
        if (faces[index].scalable) {
            continue;
        }

        if (auto warned = context.Warn(AssetDiagnosticCode::FontFaceNotScalable, index); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// 주 출력 face에 원본과 하위 face 수를 넣는다. 나머지 칸은 사용자의 설정이라 두고, 줄어든 수는
// 경고한다.
Result<void> FillFace(AssetImportContext& context, ObjectHandle face, Span<const uint8> bytes,
                      usize faceCount) noexcept {
    Array<uint8> raw(context.Registry().ObjectAllocator());
    if (auto copied = raw.TryAppend(bytes); !copied) {
        return copied;
    }

    auto bulk = context.AddBulk(face, Move(raw));
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    auto borrowed = context.Registry().ResolveForWrite<FontFace>(context.Access(), face);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    FontFace& target = *value.Value();
    const int32 count = static_cast<int32>(faceCount);
    const bool reduced = target.subFaceCount > count;
    target.sourceData = bulk.Value();
    target.subFaceCount = count;
    return reduced ? context.Warn(AssetDiagnosticCode::FontFaceCountReduced, faceCount)
                   : Result<void>::Success();
}

// 새 font의 기본 typeface에 names마다 하위 face 하나를 가리키는 entry를 둔다. 나머지 칸은 새
// Font의 기본값(OnDemand)이다.
Result<void> FillFont(AssetImportContext& context, ObjectHandle font, ObjectHandle face,
                      Span<const String> names) noexcept {
    ObjectRegistry& registry = context.Registry();
    if (registry.Names() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto borrowed = registry.ResolveForWrite<Font>(context.Access(), font);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    auto& entries = value.Value()->compositeFont.defaultTypeface.entries;
    for (usize index = 0; index < names.Size(); ++index) {
        auto name = registry.Names()->TryIntern(names[index].View());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto added = registry.AddElement(context.Access(), font, entries);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        TypefaceEntryDesc& entry = entries[added.Value()];
        entry.name = name.Value();
        entry.subFaceIndex = static_cast<int32>(index);
        if (auto pointed = registry.SetElementReference(context.Access(), font, entries,
                                                        added.Value(), entry.face, face);
            !pointed) {
            return pointed;
        }
    }

    return Result<void>::Success();
}

// 새 face를 쓰는 Font를 만든다. 이름이 찼고 다른 이름을 찾지 않으면 만들지 않는다.
Result<void> CreateFont(AssetImportContext& context, const FontFaceImportOptions& options,
                        ObjectHandle face, Span<const text::FontFaceInfo> faces) noexcept {
    Array<String> names(context.Registry().ObjectAllocator());
    // entry 하나면 첫 하위 face를 쓴다.
    if (options.entryPerSubFace && faces.Size() > 1) {
        if (auto named = MakeFontEntryNames(faces, names); !named) {
            return named;
        }
    } else {
        auto name = names.TryEmplaceBack(names.GetAllocator());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto assigned = name.Value()->TryAssign(DefaultFontEntryName); !assigned) {
            return assigned;
        }
    }

    auto font = context.CreateCompanion(FontCompanionSuffix, TypeIdOf<Font>(),
                                        options.createFont == FontCreateMode::IfMissing
                                            ? AssetImportCompanionName::SkipExisting
                                            : AssetImportCompanionName::Unique);
    if (!font) {
        return Result<void>::Failure(font.Error());
    }

    return font.Value().IsNull() ? Result<void>::Success()
                                 : FillFont(context, font.Value(), face, names.View());
}

} // namespace

FontFaceImporter::FontFaceImporter() noexcept {
    info_.id = FontFaceImporterId;
    info_.name = FontFaceImporterName;
    info_.version = FontFaceImporterVersion;
    info_.outputType = TypeIdOf<FontFace>();
    info_.optionsType = TypeIdOf<FontFaceImportOptions>();
    info_.extensions = Span<const StringView>(FontFaceExtensions);
}

Result<void> FontFaceImporter::Import(AssetImportContext& context) noexcept {
    const Span<const AssetImportSource> sources = context.Sources();
    if (sources.Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (inspector_ == nullptr) {
        Log::Error(LogFontTools,
                   "Font files cannot be imported because this program did not set the function "
                   "that opens font faces (FontFaceImporter::SetInspector)");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    FontFaceImportOptions options;
    if (const void* given = context.Options(); given != nullptr) {
        options = *static_cast<const FontFaceImportOptions*>(given);
    }

    Array<text::FontFaceInfo> faces(context.Registry().ObjectAllocator());
    if (auto checked = CheckFontFile(context, sources[0], inspector_, faces); !checked) {
        return checked;
    }

    auto face = context.Output({}, info_.outputType);
    if (!face) {
        return Result<void>::Failure(face.Error());
    }

    if (auto filled = FillFace(context, face.Value(), sources[0].bytes, faces.Size()); !filled) {
        return filled;
    }

    if (context.IsReimport() || options.createFont == FontCreateMode::No) {
        return Result<void>::Success();
    }

    return CreateFont(context, options, face.Value(), faces.View());
}

Result<void> RegisterFontFaceImporter(void* state, AssetImporterTable& table,
                                      Array<AssetImporterRegistration>& tokens) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = tokens.TryReserve(tokens.Size() + 1); !reserved) {
        return reserved;
    }

    auto registered = table.Register(*static_cast<FontFaceImporter*>(state));
    if (!registered) {
        return Result<void>::Failure(registered.Error());
    }

    (void)tokens.TryPushBack(Move(registered.Value()));
    return Result<void>::Success();
}

} // namespace rocks
