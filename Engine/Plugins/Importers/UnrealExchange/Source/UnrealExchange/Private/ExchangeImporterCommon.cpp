#include "ExchangeImporterCommon.h"
#include "ExchangeJsonRead.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <ReflectionText/TextJson.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UnrealExchange/ExchangeTextureSource.h>
#include <UnrealExchange/UnrealExchangeFormat.h>

// 교환 A2f 임포터 공용 검사 단계와 설정 적용이다(Docs/Design/UnrealExchange 10.6절 5–8번).

namespace rocks::exchange_detail {

Result<void> FailImport(AssetImportContext& context, AssetDiagnosticCode code, ErrorCode error,
                        uint64 detail) noexcept {
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    return context.Fail(code, error, detail);
}

Result<void> ReadImportDocument(AssetImportContext& context, ExchangeClass expected,
                                ExchangeAsset& asset,
                                const UnrealExchangeImportOptions*& options) noexcept {
    return ReadImportDocument(context, Span<const ExchangeClass>(&expected, 1), asset, options);
}

Result<void> ReadImportDocument(AssetImportContext& context, Span<const ExchangeClass> expected,
                                ExchangeAsset& asset,
                                const UnrealExchangeImportOptions*& options) noexcept {
    // 1. 문서(고정 역할 asset — 문맥이 정확히 하나를 준다).
    const AssetImportSource* document = nullptr;
    for (const AssetImportSource& source : context.Sources()) {
        document = source.role == UnrealExchangeAssetRole ? &source : document;
    }

    if (document == nullptr) {
        return context.Fail(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound);
    }

    ExchangeDiagnostics diagnostics(asset.blobs.GetAllocator());
    if (auto read = ReadExchangeAssetDocument(document->bytes, asset.blobs.GetAllocator(), asset,
                                              diagnostics);
        !read) {
        // 마지막 error 진단의 코드다(플러그인 error 진단은 InvalidSource — 없으면 CorruptBundle).
        AssetDiagnosticCode code = AssetDiagnosticCode::CorruptBundle;
        for (const ExchangeDiagnostic& item : diagnostics.Items()) {
            code = item.severity == ExchangeSeverity::Error ? item.code : code;
        }

        return FailImport(context, code, read.Error());
    }

    // 2·3. 클래스와 옵션 objectPath.
    bool accepted = false;
    for (const ExchangeClass type : expected) {
        accepted = accepted || asset.exchangeClass == type;
    }

    if (!accepted) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument);
    }

    options = static_cast<const UnrealExchangeImportOptions*>(context.Options());
    if (options == nullptr || options->objectPath.View() != asset.objectPath) {
        return context.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<void> CollectImportBlobs(AssetImportContext& context, const ExchangeAsset& asset,
                                Array<Span<const uint8>>& out) noexcept {
    const Span<const AssetImportSource> sources = context.Sources();
    Allocator& allocator = out.GetAllocator();
    Array<uint8> used(allocator);
    if (auto resized = used.TryResize(sources.Size()); !resized) {
        return resized;
    }

    if (auto resized = out.TryResize(asset.blobs.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < asset.blobs.Size(); ++index) {
        char hex[ContentHash::HexBytes + 1];
        asset.blobs[index].digest.ToHex(hex);
        StringBuilder<UnrealExchangeBlobRolePrefix.ByteCount() + ContentHash::HexBytes + 1> role(
            allocator);
        if (auto built = role.TryAppend(UnrealExchangeBlobRolePrefix); !built) {
            return built;
        }

        if (auto built = role.TryAppend(StringView(hex, ContentHash::HexBytes)); !built) {
            return built;
        }

        bool found = false;
        for (usize source = 0; source < sources.Size() && !found; ++source) {
            if (sources[source].role == role.View()) {
                out[index] = sources[source].bytes;
                used[source] = 1;
                found = true;
            }
        }

        if (!found) {
            return context.Fail(AssetDiagnosticCode::MissingSource, ErrorCode::NotFound, index);
        }
    }

    for (usize source = 0; source < sources.Size(); ++source) {
        const bool blobRole = sources[source].role.StartsWith(UnrealExchangeBlobRolePrefix,
                                                              StringComparison::CaseSensitive);
        if (used[source] == 0 && blobRole) {
            return context.Fail(AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument, source);
        }
    }

    for (usize index = 0; index < asset.blobs.Size(); ++index) {
        if (auto verified = VerifyExchangeBlob(asset.blobs[index], out[index]); !verified) {
            return context.Fail(AssetDiagnosticCode::CorruptBundle, verified.Error(), index);
        }
    }

    return Result<void>::Success();
}

Result<void> AddExchangeTags(AssetImportContext& context,
                             const UnrealExchangeImportOptions& options) noexcept {
    const StringView objectPath = options.objectPath.View();
    if (auto added = context.AddTag(UnrealExchangeObjectPathTag, objectPath); !added) {
        return added;
    }

    for (const String& former : options.formerPaths) {
        if (former.View() == objectPath) {
            continue;
        }

        if (auto added = context.AddTag(UnrealExchangeFormerPathsTag, former.View()); !added) {
            return added;
        }
    }

    for (const ImportTag& tag : context.PreviousTags()) {
        // 지금 objectPath는 옛 경로가 아니다(이름을 되돌린 경우 — 10.6절 7번).
        const bool kept = tag.key.View() == UnrealExchangeFormerPathsTag ||
                          tag.key.View() == UnrealExchangeObjectPathTag;
        if (kept && tag.value.View() != objectPath) {
            if (auto added = context.AddTag(UnrealExchangeFormerPathsTag, tag.value.View());
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

namespace {

// 머티리얼 data.baked 안의 키다(8.9절 2번).
constexpr StringView BakedPropertiesKey = "properties";
constexpr StringView BakedPropertyKey = "property";
constexpr StringView BakedLinearKey = "linear";
constexpr StringView BakedSourceKey = "source";
constexpr StringView ObjectPathKey = "objectPath";
constexpr StringView PhysicalMaterialMapKey = "PhysicalMaterialMap";
constexpr StringView PhysicalMaterialMapField = "physicalMaterialMap";
// UE EPhysicalMaterialMaskColor 순서의 MaskPhysicalMaterials 필드다.
constexpr StringView MaskColorFields[] = {"red",     "green",  "blue",  "cyan",
                                          "magenta", "yellow", "white", "black"};
constexpr usize MaskColorFieldCount = sizeof(MaskColorFields) / sizeof(MaskColorFields[0]);

// 설정의 참조 텍스트(UE objectPath)를 옵션 references의 AssetId로 열어 Hard로 건다(10.6절 8번).
// 필드가 Soft면 AssetId만 적는다(24.2절 4번). 대상의 타입은 두 쪽 모두 열어서 본다.
class ReferenceResolver final : public reflection_text::TextReferenceResolver {
public:
    ReferenceResolver(AssetImportContext& context, const OrderedMap<String, AssetId>& references,
                      Span<const ExchangeLocalOutput> locals) noexcept
        : context_(context), references_(references), locals_(locals) {
    }

    Result<void> Resolve(StringView text, TypeId expected, reflection_text::TextReferenceKind kind,
                         FieldValue& out) noexcept override {
        const bool isSoft = kind == reflection_text::TextReferenceKind::Soft;
        if (kind != reflection_text::TextReferenceKind::Hard && !isSoft) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 이번 임포트의 자기 출력이 먼저다(OpenAsset은 자기 출력을 받지 않는다 — UX6b2 7).
        ObjectHandle target;
        for (const ExchangeLocalOutput& local : locals_) {
            target = local.path == text ? local.object : target;
        }

        // 자기 출력을 Soft로 가리키는 교환 클래스는 없다. 있으면 id를 정하지 못하므로 거부한다.
        if (isSoft && !target.IsNull()) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const AssetId* id = nullptr;
        if (target.IsNull()) {
            id = references_.Find(text);
            if (id == nullptr) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            auto opened = context_.OpenAsset(*id);
            if (!opened) {
                return Result<void>::Failure(opened.Error());
            }

            target = opened.Value();
        }

        if (!(expected == TypeId{})) {
            auto lease = context_.Registry().AcquireType(context_.Access(), target);
            if (!lease) {
                return Result<void>::Failure(lease.Error());
            }

            if (!lease.Value().IsA(expected)) {
                return Result<void>::Failure(ErrorCode::TypeMismatch);
            }
        }

        if (isSoft) {
            out.guid = id->value;
            out.string.Clear();
            return Result<void>::Success();
        }

        out.reference = target;
        return Result<void>::Success();
    }

    Result<void> Format(reflection_text::TextReferenceKind, const FieldValue&,
                        StringBuilderBase&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

private:
    AssetImportContext& context_;
    const OrderedMap<String, AssetId>& references_;
    Span<const ExchangeLocalOutput> locals_;
};

// text(Rocks 리플렉션 JSON 객체 하나)를 output에 ImportJson하고 게시한다. 참조는
// options.references의 AssetId로 연다. 진단을 남긴 거부(값 형식·범위·모르는 키·참조 대상 불일치)는
// 덤프 내용의 문제라 InvalidSource / CorruptData다(10.3절 오류 값). 진단이 없는 InvalidArgument는
// 호출 오류라 그대로다.
Result<void> ImportTranslatedJson(AssetImportContext& context,
                                  const UnrealExchangeImportOptions& options, StringView text,
                                  ObjectHandle output, Allocator& allocator,
                                  Span<const ExchangeLocalOutput> locals = {}) noexcept {
    JsonDocument document(allocator);
    const JsonError parsed = document.Parse(text);
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!parsed.Succeeded()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ReferenceResolver resolver(context, options.references, locals);
    reflection_text::TextCodecOptions codec;
    codec.resolver = &resolver;
    reflection_text::TextDiagnostics diagnostics(allocator);
    auto prepared = reflection_text::ImportJson(
        document.Root(),
        reflection_text::AssignmentTarget::Live(context.Registry(), context.Access(), output),
        codec, diagnostics);
    if (!prepared) {
        const bool content =
            prepared.Error() == ErrorCode::InvalidArgument && diagnostics.Count() != 0;
        return content ? context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData)
                       : Result<void>::Failure(prepared.Error());
    }

    if (auto published = prepared.Value().Publish(); !published) {
        return Result<void>::Failure(published.Error());
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ImportExchangeJson(AssetImportContext& context,
                                const UnrealExchangeImportOptions& options, StringView text,
                                ObjectHandle output, Allocator& allocator,
                                Span<const ExchangeLocalOutput> locals) noexcept {
    return ImportTranslatedJson(context, options, text, output, allocator, locals);
}

Result<void> CreateBakedTextures(AssetImportContext& context, const ExchangeAsset& asset,
                                 Span<const Span<const uint8>> blobs,
                                 ExchangeBakedOutputs& out) noexcept {
    const JsonValue properties = Member(Member(asset.data, ExchangeBakedKey), BakedPropertiesKey);
    if (!properties.IsArray() || properties.Size() != ExchangeBakedPropertyCount) {
        return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, 0);
    }

    for (usize index = 0; index < ExchangeBakedPropertyCount; ++index) {
        const JsonValue property = properties.At(index);
        const JsonValue name = Member(property, BakedPropertyKey);
        const JsonValue linear = Member(property, BakedLinearKey);
        if (!name.IsString() || name.GetString() != ExchangeBakedPropertyNames[index] ||
            !linear.IsBool()) {
            return context.Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, index);
        }

        // 원본 변환(4.6절 2번 — Texture2D 규칙).
        Allocator& allocator = context.Registry().ObjectAllocator();
        ExchangeTextureSource converted(allocator);
        ExchangeTextureFailure failure;
        if (auto made = ConvertExchangeTextureSourceValue(asset, Member(property, BakedSourceKey),
                                                          ExchangeClass::Texture2D, blobs,
                                                          converted, failure);
            !made) {
            return failure.code == AssetDiagnosticCode::None
                       ? Result<void>::Failure(made.Error())
                       : context.Fail(failure.code, made.Error(), index);
        }

        auto output = context.Output(ExchangeBakedOutputKeys[index], TypeIdOf<Texture2D>());
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const uint32 sizeX = converted.sizeX;
        const uint32 sizeY = converted.sizeY;
        const uint32 slices = converted.numSlices;
        const uint32 mips = converted.numMips;
        const TextureSourceFormat format = converted.format;
        auto bulk = context.AddBulk(output.Value(), Move(converted.pixels));
        if (!bulk) {
            return Result<void>::Failure(bulk.Error());
        }

        {
            auto borrowed =
                context.Registry().ResolveForWrite<Texture>(context.Access(), output.Value());
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return Result<void>::Failure(value.Error());
            }

            // 원본과 UX6b2 2의 설정이다(나머지 필드는 새 임포트 기본값·재임포트 그대로).
            Texture& texture = *value.Value();
            texture.source.format = format;
            texture.source.sizeX = sizeX;
            texture.source.sizeY = sizeY;
            texture.source.numSlices = slices;
            texture.source.numMips = mips;
            texture.source.numLayers = 1;
            texture.source.bulk = bulk.Value();
            texture.srgb = linear.GetBool() ? 0 : 1;
            texture.compressionSettings = ExchangeBakedCompression(index);
            // samplerType이 V10을 지나도록 기대 종류를 바꾸는 필드도 정한다(재임포트에 남은 값이
            // 가상·Data 종류를 기대하게 하지 않는다 — UX6b2 2).
            texture.virtualTextureStreaming = false;
            texture.lodGroup = TextureGroup::World;
        }

        auto id = OutermostPackageId(context.Registry(), context.Access(), output.Value());
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        out.objects[index] = output.Value();
        out.textures[index].asset = id.Value();
        out.textures[index].srgb = !linear.GetBool();
    }

    return Result<void>::Success();
}

Result<void> ApplyExchangeSettings(AssetImportContext& context, const ExchangeAsset& asset,
                                   const UnrealExchangeImportOptions& options,
                                   Span<const ExchangeSettingRow> rows, ObjectHandle output,
                                   Allocator& allocator) noexcept {
    StringBuilder<> text(allocator);
    JsonWriter writer(text);
    Array<ExchangeSettingWarning> warnings(allocator);
    ExchangeSettingInput input;
    input.settings = asset.settings;
    input.rows = rows;
    input.output = asset.exchangeClass;
    input.references = &options.references;
    // 번역의 CorruptData만 덤프 내용이다. 행 표 결함·writer 오류는 진단 코드 없이 그대로다
    // (UnrealExchange 5.5절 4번 — 정적 메시와 같은 분담).
    if (auto translated = TranslateExchangeSettings(input, writer, warnings); !translated) {
        return translated.Error() == ErrorCode::CorruptData
                   ? context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData)
                   : Result<void>::Failure(translated.Error());
    }

    if (auto finished = writer.Finish(); !finished) {
        return Result<void>::Failure(finished.Error());
    }

    if (auto imported = ImportTranslatedJson(context, options, text.View(), output, allocator);
        !imported) {
        return imported;
    }

    for (const ExchangeSettingWarning& warning : warnings) {
        if (auto warned = context.Warn(warning.code, warning.detail); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

namespace {

// 덤프의 참조 값에서 objectPath를 읽는다. 값이 없거나 null이면 빈 경로다. 참조 모양
// ({"objectPath": 문자열} — 다른 멤버 없음)이 아니면 거짓이다.
bool ReadReferencePath(JsonValue reference, StringView& path) noexcept {
    path = StringView();
    if (!reference.IsValid() || reference.IsNull()) {
        return true;
    }

    const JsonValue text = Member(reference, ObjectPathKey);
    if (!text.IsString() || reference.Size() != 1) {
        return false;
    }

    path = text.GetString();
    return true;
}

} // namespace

Result<void> ImportReferenceField(AssetImportContext& context,
                                  const UnrealExchangeImportOptions& options, ObjectHandle output,
                                  StringView field, JsonValue reference,
                                  Allocator& allocator) noexcept {
    StringView objectPath;
    if (!ReadReferencePath(reference, objectPath)) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    }

    // 대상이 없거나(빈 objectPath — UE null) references에 없으면 비운다(재임포트가 옛 참조를 남기지
    // 않게 — 누락 진단은 계획이 냈다).
    const bool linked = !objectPath.IsEmpty() && options.references.Find(objectPath) != nullptr;
    StringBuilder<> text(allocator);
    JsonWriter writer(text);
    if (auto written = writer.BeginObject(); !written) {
        return written;
    }

    if (auto key = writer.Key(field); !key) {
        return key;
    }

    if (auto value = linked ? writer.String(objectPath) : writer.Null(); !value) {
        return value;
    }

    if (auto ended = writer.EndObject(); !ended) {
        return ended;
    }

    if (auto finished = writer.Finish(); !finished) {
        return Result<void>::Failure(finished.Error());
    }

    return ImportTranslatedJson(context, options, text.View(), output, allocator);
}

namespace {

// {physicalMaterialMap: {red: 참조, …}}를 쓴다. slots는 참조 여덟의 배열이거나 없는 값이다.
// references에 없는 대상은 null이다.
Result<void> WriteMaterialMap(JsonWriter& writer, JsonValue slots,
                              const UnrealExchangeImportOptions& options) noexcept {
    if (auto opened = writer.BeginObject(); !opened) {
        return opened;
    }

    if (auto key = writer.Key(PhysicalMaterialMapField); !key) {
        return key;
    }

    if (auto opened = writer.BeginObject(); !opened) {
        return opened;
    }

    for (usize index = 0; index < MaskColorFieldCount; ++index) {
        if (auto key = writer.Key(MaskColorFields[index]); !key) {
            return key;
        }

        // 모양은 호출한 쪽이 보았다.
        StringView path;
        (void)ReadReferencePath(slots.IsArray() ? slots.At(index) : JsonValue(), path);
        const bool linked = !path.IsEmpty() && options.references.Find(path) != nullptr;
        if (auto value = linked ? writer.String(path) : writer.Null(); !value) {
            return value;
        }
    }

    if (auto closed = writer.EndObject(); !closed) {
        return closed;
    }

    return writer.EndObject();
}

} // namespace

Result<void> ImportPhysicalMaterialMap(AssetImportContext& context,
                                       const UnrealExchangeImportOptions& options,
                                       JsonValue settings, ObjectHandle output,
                                       Allocator& allocator) noexcept {
    const JsonValue slots = Member(settings, PhysicalMaterialMapKey);
    if (slots.IsValid() && (!slots.IsArray() || slots.Size() != MaskColorFieldCount)) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData);
    }

    for (usize index = 0; slots.IsValid() && index < MaskColorFieldCount; ++index) {
        StringView path;
        if (!ReadReferencePath(slots.At(index), path)) {
            return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, index);
        }
    }

    StringBuilder<1024> text(allocator);
    JsonWriter writer(text);
    if (auto written = WriteMaterialMap(writer, slots, options); !written) {
        return written;
    }

    if (auto finished = writer.Finish(); !finished) {
        return Result<void>::Failure(finished.Error());
    }

    return ImportTranslatedJson(context, options, text.View(), output, allocator);
}

// 머티리얼 스키마 진단이다(MaterialCook 파일 임포터와 같다 — 오류가 있으면 InvalidSource, 경고는
// MaterialTranslationWarning).
Result<void> ValidateMaterialGraphSchema(AssetImportContext& context,
                                         const nodegraph::NodeTypeRegistry& registry,
                                         const nodegraph::GraphDocument& graph) noexcept {
    Allocator& allocator = context.Registry().ObjectAllocator();
    const nodegraph::GraphSchema* schema = registry.FindSchema(graph.domain);
    if (schema == nullptr) {
        return context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument, 0);
    }

    nodegraph::GraphDiagnosticList diagnostics(allocator);
    const nodegraph::GraphReadView view(graph, registry);
    if (auto validated = schema->Validate(view, diagnostics); !validated) {
        return validated;
    }

    // 첫 오류의 진단 코드를 detail로 둔다. info는 남기지 않는다.
    bool failed = false;
    uint64 firstError = 0;
    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        if (item.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            firstError = failed ? firstError : item.code;
            failed = true;
        } else if (item.severity == nodegraph::GraphDiagnosticSeverity::Warning) {
            if (auto warned =
                    context.Warn(AssetDiagnosticCode::MaterialTranslationWarning, item.code);
                !warned) {
                return warned;
            }
        }
    }

    return failed ? context.Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                                 firstError)
                  : Result<void>::Success();
}

Result<void> FailTranslation(AssetImportContext& context, AssetDiagnosticCode code, ErrorCode error,
                             uint64 detail) noexcept {
    return code == AssetDiagnosticCode::None ? Result<void>::Failure(error)
                                             : context.Fail(code, error, detail);
}

Result<void> ForwardSettingWarnings(AssetImportContext& context,
                                    Span<const ExchangeSettingWarning> warnings) noexcept {
    for (const ExchangeSettingWarning& warning : warnings) {
        if (auto warned = context.Warn(warning.code, warning.detail); !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::exchange_detail
