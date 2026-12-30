#pragma once

#include "AssetImportSceneTestSupport.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetDatabase/ImportRecord.h>

// 번호 붙은 파일을 하나씩 읽는 시험 임포터와 장면이다(Docs/Design/AssetSystem 7.1절 28 A2m —
// 번호·하나씩 읽기 시험과 큰 bulk 시험이 같이 쓴다).
namespace rocks::import_sequence_test {

using namespace rocks::import_scene_test;
using reflection_text::TextDiagnostics;

inline constexpr StringView FrameExtensions[] = {"tframe"};
inline constexpr StringView FramePrefixes[] = {"frame:"};
inline constexpr StringView SingleImporterName = "FrameImporter";
inline constexpr StringView SequenceImporterName = "FrameSequenceImporter";
inline constexpr uint64 FrameImporterGroup = 0x494d50540003ull;
inline constexpr usize MaxSeenNumbers = 300;

// 파일 하나를 맡는 임포터(sequence 거짓 — 확장자 기본)와 시퀀스 임포터의 정보다.
inline AssetImporterInfo FrameInfo(bool sequence) noexcept {
    AssetImporterInfo info;
    info.id = Guid{FrameImporterGroup, sequence ? 2u : 1u};
    info.name = sequence ? SequenceImporterName : SingleImporterName;
    info.version = 1;
    info.outputType = IdOf<TestAsset>();
    info.extensions = sequence ? Span<const StringView>() : Span<const StringView>(FrameExtensions);
    info.rolePrefixes = sequence ? Span<const StringView>(FramePrefixes) : Span<const StringView>();
    info.inspectsSource = true;
    info.findsNumberedFiles = true;
    info.readsSourcesOnDemand = true;
    info.maxSources = sequence ? DefaultImporterSources : 1;
    return info;
}

// 임포트 도중의 일이다(파일 바꾸기, 취소).
class FrameReadHook {
public:
    virtual void OnRead(AssetImportContext& context, usize index) noexcept = 0;
    // 임포트 창의 내용을 만드는 동안이다.
    virtual void OnPreview() noexcept {
    }
    // 임포터가 bulk를 모두 더한 뒤다.
    virtual void OnBulkAdded() noexcept {
    }

protected:
    ~FrameReadHook() = default;
};

// 원본마다 `value=<정수>`를 읽어 더하고, bulkBytes가 있으면 원본마다 bulk 하나를 더한다.
class FrameImporter final : public AssetImporter {
public:
    explicit FrameImporter(const AssetImporterInfo& info) noexcept : info_(info) {
    }

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    Result<void> Inspect(const AssetImportSource& source,
                         AssetImportInspection& out) noexcept override {
        ++inspections;
        lastCanChoose = out.canChooseImporter;
        lastInspectBytes = source.bytes.Size();
        lastMainNumber = source.number;
        lastFiles = out.numberedFiles.Size();
        const bool sequence = !info_.rolePrefixes.IsEmpty();
        if (!sequence && (!out.canChooseImporter || out.numberedFiles.Size() < 2)) {
            return Result<void>::Success();
        }

        out.importer = SequenceImporterName;
        for (const AssetImportNumberedFile& file : out.numberedFiles) {
            for (uint32 time = 0; time < (duplicateRoles ? 2u : 1u); ++time) {
                if (file.number == source.number) {
                    continue;
                }

                if (auto added = out.AddNumberedFile(FramePrefixes[0], file); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    Result<void> Import(AssetImportContext& context) noexcept override {
        ++calls;
        if (context.Options() != nullptr) {
            lastScale =
                static_cast<const asset_fixture::TestImportOptions*>(context.Options())->scale;
        }

        const usize count = context.Sources().Size();
        lastSources = count;
        int64 total = 0;
        for (usize index = 0; index < count && index < readLimit; ++index) {
            const AssetImportSource& source = context.Sources()[index];
            CHECK(source.bytes.IsEmpty() == info_.readsSourcesOnDemand);
            if (index < MaxSeenNumbers) {
                numbers[index] = source.number;
            }

            for (uint32 time = 0; time < readTimes; ++time) {
                auto bytes = context.ReadSource(index);
                if (!bytes) {
                    lastReadError = bytes.Error();
                    return Result<void>::Failure(bytes.Error());
                }

                StringView text;
                if (time == 0 && FindLine(bytes.Value(), "value", text)) {
                    auto parsed = TryParseInt64(text);
                    total += parsed ? parsed.Value() : 0;
                }

                if (hook != nullptr) {
                    hook->OnRead(context, index);
                }
            }

            if (auto reported = context.ReportProgress(index + 1, count); !reported) {
                return reported;
            }
        }

        CHECK(context.ReadSource(count).Error() == ErrorCode::InvalidArgument);
        auto made = context.Output({}, info_.outputType);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        TestAsset* asset = Pointer<TestAsset>(context.Registry(), made.Value());
        asset->value = static_cast<int32>(total);
        asset->pixels = {};
        for (usize index = oneBulk && count != 0 ? count - 1 : 0; index < count && bulkBytes != 0;
             ++index) {
            Array<uint8> raw(context.Registry().ObjectAllocator());
            if (auto sized = raw.TryResize(bulkBytes); !sized) {
                return sized;
            }

            for (usize at = 0; at < bulkBytes; ++at) {
                raw[at] = static_cast<uint8>(at * 7 + index + bulkSeed);
            }

            auto added = context.AddBulk(made.Value(), rocks::Move(raw));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            asset->pixels = added.Value();
        }

        if (hook != nullptr) {
            hook->OnBulkAdded();
        }

        return failAfterBulk ? Result<void>::Failure(ErrorCode::Cancelled)
                             : Result<void>::Success();
    }

    // `layers=<이름>,<이름>`이 있으면 이름마다 후보 하나를 준다. 첫 후보는 빈 값이고 두 칸의 처음
    // 값은 첫 이름이다. `layers`가 없으면 고를 것이 없다. `error=<이름>`은 그 오류다.
    Result<void> PreviewOptions(const AssetImportSource& source,
                                AssetImportOptionPreview& out) noexcept override {
        ++previews;
        lastPreviewNumber = source.number;
        CHECK(!source.bytes.IsEmpty());
        if (hook != nullptr) {
            hook->OnPreview();
        }

        StringView text;
        if (FindLine(source.bytes, "error", text)) {
            return Result<void>::Failure(text == "unsupported" ? ErrorCode::Unsupported
                                                               : ErrorCode::CorruptData);
        }

        if (!FindLine(source.bytes, "layers", text)) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (offersApplyToAll) {
            out.applyToAllLabel = Text::FromValue("Apply to All Frames");
        }

        Allocator& allocator = out.rows.GetAllocator();
        AssetImportChoiceList layers(allocator);
        AssetImportChoice none(allocator);
        if (auto added = layers.choices.TryPushBack(rocks::Move(none)); !added) {
            return added;
        }

        while (!text.IsEmpty()) {
            usize end = 0;
            while (end < text.ByteCount() && text.Data()[end] != ',') {
                ++end;
            }

            AssetImportChoice layer(allocator);
            if (auto named = layer.value.TryAssign(text.SliceBytes(0, end)); !named) {
                return named;
            }

            layer.label = Text::FromValue(layer.value.View());
            if (auto added = layers.choices.TryPushBack(rocks::Move(layer)); !added) {
                return added;
            }

            const usize next = end < text.ByteCount() ? end + 1 : end;
            text = text.SliceBytes(next, text.ByteCount() - next);
        }

        if (auto added = out.choiceLists.TryPushBack(rocks::Move(layers)); !added) {
            return added;
        }

        AssetImportOptionGroup group;
        group.rowCount = brokenPreview ? 3 : 2;
        if (auto added = out.groups.TryPushBack(rocks::Move(group)); !added) {
            return added;
        }

        if (auto added = out.AddRow("scale", {}, 0, 1, true); !added) {
            return added;
        }

        return out.AddRow("failAt", {}, 0, 1, false);
    }

    AssetImporterInfo info_;
    uint32 previews = 0;
    int32 lastPreviewNumber = 0;
    // 나머지 파일에도 적용할지 묻게 한다.
    bool offersApplyToAll = false;
    // 칸보다 긴 묶음을 답한다(계약 위반).
    bool brokenPreview = false;
    uint32 calls = 0;
    // 마지막 Import가 받은 옵션의 값이다.
    int32 lastScale = 0;
    uint32 inspections = 0;
    // 마지막 Inspect가 받은 것이다.
    bool lastCanChoose = false;
    usize lastInspectBytes = 0;
    int32 lastMainNumber = 0;
    usize lastFiles = 0;
    // 마지막 Import가 받은 원본 수와 그 번호(받은 순서), 마지막 읽기 오류다.
    usize lastSources = 0;
    int32 numbers[MaxSeenNumbers] = {};
    ErrorCode lastReadError = ErrorCode::None;
    // 시험이 정하는 행동이다.
    bool duplicateRoles = false;
    usize readLimit = MaxSize;
    uint32 readTimes = 1;
    usize bulkBytes = 0;
    // 마지막 원본의 bulk만 더한다(필드가 가리키지 않는 bulk를 만들지 않는다).
    bool oneBulk = false;
    bool failAfterBulk = false;
    uint32 bulkSeed = 0;
    FrameReadHook* hook = nullptr;
};

// 두 임포터를 등록한 장면이다. 원본은 SourceArt/Seq 아래에 둔다.
struct SequenceScene {
    SequenceScene(AssetEnv& env, Sources& sources, const char* tag,
                  AssetImporterInfo singleInfo = FrameInfo(false),
                  AssetImporterInfo sequenceInfo = FrameInfo(true)) noexcept
        : env(env), base(env, sources, tag), single(singleInfo), sequence(sequenceInfo),
          diagnostics(env.allocator), result(env.allocator), warnings(env.allocator) {
        auto first = base.importers.Register(single);
        auto second = base.importers.Register(sequence);
        ready = base.ready && first && second && base.files.AddDirectory("SourceArt/Seq");
        if (first && second) {
            singleToken = rocks::Move(first.Value());
            sequenceToken = rocks::Move(second.Value());
        }
    }

    // SourceArt/Seq/<name>에 `value=<value>`를 둔다.
    bool Put(StringView name, int32 value) noexcept {
        StringBuilder<64> path(env.allocator);
        StringBuilder<32> text(env.allocator);
        return path.TryAppendFormat("SourceArt/Seq/{}", name) &&
               text.TryAppendFormat("value={}", value) && base.PutSource(path.View(), text.View());
    }

    void Remove(StringView name) noexcept {
        StringBuilder<64> path(env.allocator);
        CHECK(path.TryAppendFormat("SourceArt/Seq/{}", name));
        base.files.Remove(path.View());
    }

    String Path(StringView name) noexcept {
        StringBuilder<64> path(env.allocator);
        CHECK(path.TryAppendFormat("SourceArt/Seq/{}", name));
        return base.Absolute(env.allocator, path.View());
    }

    Result<void> Import(AssetService& service, StringView target, StringView name,
                        StringView importer = {}) noexcept {
        const String file = Path(name);
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
        warnings.Clear();
        failure = {};
        return Remember(service.Import(base.lock, target, inputs, importer, {}, diagnostics, result,
                                       &warnings, &failure));
    }

    Result<void> Reimport(AssetService& service, StringView target,
                          Span<const AssetImportSourceInput> overrides = {},
                          bool replace = false) noexcept {
        warnings.Clear();
        failure = {};
        return Remember(service.Reimport(base.lock, target, overrides, {}, diagnostics, result,
                                         &warnings, &failure, replace));
    }

    // 성공한 임포트의 주 출력을 적어 둔다(실패한 호출은 result를 비운다).
    Result<void> Remember(Result<void> outcome) noexcept {
        asset = outcome ? result.id : asset;
        return outcome;
    }

    // 마지막 결과가 이 진단으로 실패했는지다.
    bool Failed(const Result<void>& outcome, AssetDiagnosticCode code, ErrorCode error,
                uint64 detail = 0) const noexcept {
        return !outcome && outcome.Error() == error && failure.code == code &&
               failure.error == error && failure.detail == detail;
    }

    // 마지막으로 성공한 임포트의 저장된 주 출력 value다(다시 연 패키지는 닫는다).
    int32 Value(AssetService& service) noexcept {
        if (!service.Packages().Open(asset)) {
            return -1;
        }

        const TestAsset* opened = Representative(service.Packages(), asset);
        const int32 value = opened != nullptr ? opened->value : -1;
        CHECK(service.Packages().Close(asset));
        return value;
    }

    // 저장된 패키지 file(루트 아래 경로)의 소유 기록이다.
    Result<ImportRecord> Record(StringView file) noexcept {
        auto package = ReadFile(env, base, file);
        return package ? ReadImportRecord(env.allocator, asset, package.Value().importRecord)
                       : Result<ImportRecord>::Failure(package.Error());
    }

    AssetEnv& env;
    ImportScene base;
    FrameImporter single;
    FrameImporter sequence;
    AssetImporterRegistration singleToken;
    AssetImporterRegistration sequenceToken;
    TextDiagnostics diagnostics;
    AssetImportResult result;
    AssetId asset{};
    Array<EditorWarning> warnings;
    AssetDiagnostic failure;
    bool ready = false;
};

} // namespace rocks::import_sequence_test
