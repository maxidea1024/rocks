#pragma once

#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../../AudioTools/Tests/SoundClipImportTestSupport.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AudioAssets/DialogueContextMapping.generated.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueVoice.generated.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioTools/SoundClipImporter.h>
#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Csv.h>
#include <Core/Text/StringBuilder.h>
#include <DialogueTools/DialogueScriptCommandlets.h>
#include <Localization/Text.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextAssignments.h>
#include <TestSupport/Test.h>
#include <TextCatalog/CatalogFiles.h>

#include <cstdio>

// 녹음 대본 명령 시험의 도우미다(Docs/Design/AudioSystem 3.59.6절): 디스크 임시 프로젝트에 목소리·
// 대사 줄·clip·번역 파일·녹음 파일을 만들고 명령을 이 프로세스에서 부른다.
namespace rocks::dialogue_test {

inline constexpr AssetId GuardId{Guid{0x4449414c4f47ull, 1}};
inline constexpr AssetId QueenId{Guid{0x4449414c4f47ull, 2}};
inline constexpr AssetId CrowdId{Guid{0x4449414c4f47ull, 3}};
inline constexpr AssetId HaltId{Guid{0x4449414c4f47ull, 11}};
inline constexpr AssetId GreetId{Guid{0x4449414c4f47ull, 12}};
// 폴더에 같은 이름의 파일이 있어도 되는 상한이다(시험 파일은 작다).
inline constexpr uint64 MaxTestFileBytes = 1u << 24;
// 열을 찾지 못했을 때 Cell이 돌려주는 값이다.
inline constexpr StringView MissingCell = "<missing>";

// 문맥 하나의 내용이다.
struct ContextSpec {
    AssetId speaker{};
    AssetId firstTarget{};
    AssetId secondTarget{};
    // 비어 있지 않으면 문맥 글자로 켠다.
    const Text* text = nullptr;
};

struct DialogueScene {
    explicit DialogueScene(const char* tag) noexcept
        : disk(tag), captured(allocator), script(allocator) {
        context.allocator = &allocator;
        context.modules = &rocks::test::ProcessModules();
        context.typeModule = "AudioAssets";
        context.importers.registerImporters = &RegisterSoundClipImporter;
        context.importers.state = &importer;
        ready = disk.ready && projectOption_.TryAppendFormat("--project={}", disk.root.Root());
    }

    // 프로젝트를 쓰기 세션으로 열어 body(session)를 부른다.
    template <class Body>
    bool Edit(Body&& body) noexcept {
        commandlet_test::Captured quiet(allocator);
        commandlet_host::EditSession session(context);
        Result<int32> failure = Result<int32>::Success(1);
        CommandletOutput output = quiet.Output();
        if (!commandlet_host::OpenSession(output, allocator, "dialogue-tools-test",
                                          disk.root.Root(), {}, {}, true, session, failure)) {
            std::fprintf(stderr, "%.*s\n", static_cast<int>(quiet.error.ByteCount()),
                         quiet.error.View().Data());
            return false;
        }

        return body(session);
    }

    // path에 T 에셋을 만들고 fill(objects, handle, asset)로 채워 저장한다.
    template <class T, class Fill>
    bool Make(StringView path, AssetId id, Fill&& fill) noexcept {
        return Edit([&](commandlet_host::EditSession& session) noexcept {
            auto logical = ParseLogicalPath(allocator, path);
            EditorPackageSet& set = session.service->Packages();
            ObjectRegistry& objects = set.Registry();
            if (!logical) {
                return false;
            }

            auto package = set.Create(logical.Value(), GeneratedType<T>::Id(), id);
            if (!package) {
                return false;
            }

            {
                const ObjectAccessContext access = objects.OwnerAccess();
                ObjectAccessScope scope(access);
                auto asset = objects.FindChild(access, package.Value(), StringView());
                if (!asset) {
                    return false;
                }

                auto value = objects.ResolveForWrite<T>(access, asset.Value());
                if (!value || !fill(objects, asset.Value(), *value.Value().Get().Value())) {
                    return false;
                }
            }

            return set.Save(id, session.lock, EditorSaveOptions{}, &session.warnings).IsOk();
        });
    }

    bool MakeVoice(StringView path, AssetId id, GrammaticalGender gender,
                   GrammaticalNumber plurality) noexcept {
        return Make<DialogueVoice>(
            path, id, [&](ObjectRegistry&, ObjectHandle, DialogueVoice& voice) noexcept {
                voice.gender = gender;
                voice.plurality = plurality;
                return true;
            });
    }

    // Guard(남·단수)·Queen(여·단수)·Crowd(섞임·복수)다.
    bool MakeVoices() noexcept {
        return MakeVoice("/Game/Voices/Guard", GuardId, GrammaticalGender::Masculine,
                         GrammaticalNumber::Singular) &&
               MakeVoice("/Game/Voices/Queen", QueenId, GrammaticalGender::Feminine,
                         GrammaticalNumber::Singular) &&
               MakeVoice("/Game/Voices/Crowd", CrowdId, GrammaticalGender::Mixed,
                         GrammaticalNumber::Plural);
    }

    bool MakeLine(StringView path, AssetId id, const Text& spoken, StringView direction,
                  Span<const ContextSpec> contexts) noexcept {
        return Make<DialogueLine>(
            path, id,
            [&](ObjectRegistry& objects, ObjectHandle handle, DialogueLine& line) noexcept {
                line.spokenText = spoken.Clone();
                if (!line.voiceActorDirection.TryAssign(direction)) {
                    return false;
                }

                for (const ContextSpec& spec : contexts) {
                    auto index = objects.AddElement(objects.OwnerAccess(), handle, line.contexts);
                    if (!index || !Fill(line.contexts[index.Value()], spec)) {
                        return false;
                    }
                }

                return true;
            });
    }

    // 에셋의 값을 대입 텍스트로 고친다(`contexts[0].clip=/Game/…`).
    bool Assign(StringView path, StringView text) noexcept {
        return Edit([&](commandlet_host::EditSession& session) noexcept {
            reflection_text::TextAssignment assignment;
            if (!reflection_text::MakeTextAssignment(text, 0, assignment)) {
                return false;
            }

            reflection_text::TextDiagnostics diagnostics(allocator);
            return session.service
                ->Set(session.lock, path,
                      Span<const reflection_text::TextAssignment>(&assignment, 1), false,
                      diagnostics, &session.warnings, nullptr)
                .IsOk();
        });
    }

    bool MovePackage(StringView from, StringView to) noexcept {
        return Edit([&](commandlet_host::EditSession& session) noexcept {
            AssetMoveResult result(allocator);
            return session.service->Move(session.lock, from, to, result, &session.warnings, nullptr)
                .IsOk();
        });
    }

    // 임포트한 것이 아닌 빈 clip이다.
    bool MakeBareClip(StringView path, AssetId id) noexcept {
        return Make<SoundClip>(
            path, id, [](ObjectRegistry&, ObjectHandle, SoundClip&) noexcept { return true; });
    }

    // path 에셋을 읽어 look(asset)의 값을 돌려준다(열지 못하면 거짓).
    template <class T, class Look>
    bool Read(StringView path, Look&& look) noexcept {
        return Edit([&](commandlet_host::EditSession& session) noexcept {
            auto logical = ParseLogicalPath(allocator, path);
            if (!logical) {
                return false;
            }

            auto entry = session.service->Index().FindByPath(logical.Value());
            if (!entry) {
                return false;
            }

            EditorPackageSet& set = session.service->Packages();
            auto package = set.Open(entry.Value()->id, &session.warnings, nullptr);
            if (!package) {
                return false;
            }

            ObjectRegistry& objects = set.Registry();
            const ObjectAccessContext access = objects.OwnerAccess();
            ObjectAccessScope scope(access);
            auto asset = objects.FindChild(access, package.Value(), StringView());
            if (!asset) {
                return false;
            }

            auto value = objects.Resolve<T>(access, asset.Value());
            return value && look(objects, *value.Value().Get().Value());
        });
    }

    // 색인에 path 에셋이 있는지다.
    bool Has(StringView path) noexcept {
        return !IdOf(path).IsNull();
    }

    // path 에셋의 id다(없으면 null).
    AssetId IdOf(StringView path) noexcept {
        AssetId id{};
        (void)Edit([&](commandlet_host::EditSession& session) noexcept {
            auto logical = ParseLogicalPath(allocator, path);
            if (!logical) {
                return false;
            }

            if (auto entry = session.service->Index().FindByPath(logical.Value()); entry) {
                id = entry.Value()->id;
            }

            return true;
        });
        return id;
    }

    // line의 index번째 문맥에 걸린 clip의 id다(없으면 null).
    AssetId ClipOf(StringView line, usize index) noexcept {
        AssetId id{};
        CHECK(Read<DialogueLine>(
            line, [&](ObjectRegistry& objects, const DialogueLine& value) noexcept {
                if (index >= value.contexts.Size()) {
                    return false;
                }

                const ObjectHandle clip = value.contexts[index].clip.Handle();
                if (clip.IsNull()) {
                    return true;
                }

                auto resolved = objects.Resolve<SoundClip>(objects.OwnerAccess(), clip);
                if (!resolved) {
                    return false;
                }

                id = resolved.Value().Get().Value()->Id();
                return true;
            }));
        return id;
    }

    // clip의 frame 수와 볼륨이 맞는지다(녹음마다 길이를 달리해 어느 파일인지 가린다).
    bool ClipIs(StringView path, uint32 frames, float volume = 1.0f) noexcept {
        return Read<SoundClip>(path, [&](ObjectRegistry&, const SoundClip& clip) noexcept {
            if (clip.frameCount != frames || clip.volume != volume) {
                std::fprintf(stderr, "clip has %u frames, volume %f\n", clip.frameCount,
                             static_cast<double>(clip.volume));
                return false;
            }

            return true;
        });
    }

    // frames 길이의 모노 WAV를 relative에 쓴다.
    bool WriteWav(StringView relative, uint32 frames) noexcept {
        sound_import_test::Bytes samples(allocator);
        for (uint32 index = 0; index < frames; ++index) {
            samples.Le16(index & 0x3FFF);
        }

        sound_import_test::Bytes file(allocator);
        sound_import_test::BuildWav(file, sound_import_test::WavSpec{}, samples.View());
        return disk.WriteFile(relative, StringView(reinterpret_cast<const char*>(file.data.Data()),
                                                   file.data.Size()));
    }

    // 에셋 문구의 원문 파일과 culture 번역 파일을 쓴다(entries는 texts 안 내용).
    bool WriteTexts(StringView culture, StringView entries) noexcept {
        StringBuilder<4096> file(allocator);
        file.Append("{\n  format: 1,\n  culture: \"")
            .Append(culture)
            .Append("\",\n  domain: \"Dialogue\",\n  texts: {\n")
            .Append(entries)
            .Append("  },\n}\n");
        StringBuilder<256> path(allocator);
        path.Append("Content/Localization/").Append(culture).Append("/Assets");
        if (!file.Status() || !path.Status()) {
            return false;
        }

        for (const StringView folder :
             {StringView("Content"), StringView("Content/Localization")}) {
            (void)disk.MakeDirectory(folder);
        }

        StringBuilder<256> parent(allocator);
        parent.Append("Content/Localization/").Append(culture);
        (void)disk.MakeDirectory(parent.View());
        (void)disk.MakeDirectory(path.View());
        path.Append("/Dialogue.json5");
        return path.Status() && disk.WriteFile(path.View(), file.View());
    }

    // 명령을 부른다(--project는 붙여 준다). 종료 코드다(Result 실패면 -1).
    int32 Run(Result<int32> (*command)(void*, Span<const StringView>, CommandletOutput&) noexcept,
              std::initializer_list<StringView> given) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        Array<StringView> args(allocator);
        CHECK(args.TryPushBack(projectOption_.View()));
        for (const StringView one : given) {
            CHECK(args.TryPushBack(one));
        }

        CommandletOutput output = captured.Output();
        auto ran = command(&context, args.View(), output);
        return ran ? ran.Value() : -1;
    }

    int32 Export(StringView culture) noexcept {
        StringBuilder<256> cultureOption(allocator);
        StringBuilder<256> outOption(allocator);
        cultureOption.Append("--culture=").Append(culture);
        outOption.Append("--out=").Append(disk.root.Root()).Append("/Script.csv");
        const int32 code = Run(&commandlet_host::RunDialogueScriptExportCommand,
                               {cultureOption.View(), outOption.View()});
        script.Clear();
        return code == 0 && !LoadScript() ? -2 : code;
    }

    int32 Import(StringView culture, StringView extra = {}) noexcept {
        StringBuilder<256> cultureOption(allocator);
        StringBuilder<256> audioOption(allocator);
        cultureOption.Append("--culture=").Append(culture);
        audioOption.Append("--audio=").Append(disk.root.Root()).Append("/Audio");
        return extra.IsEmpty() ? Run(&commandlet_host::RunDialogueScriptImportCommand,
                                     {cultureOption.View(), audioOption.View()})
                               : Run(&commandlet_host::RunDialogueScriptImportCommand,
                                     {cultureOption.View(), audioOption.View(), extra});
    }

    // 요약 줄이 text로 시작하는지다(아니면 두 출력을 보인다).
    bool Says(StringView text) noexcept {
        const bool found = captured.out.View().Contains(text, StringComparison::CaseSensitive);
        if (!found) {
            Show();
        }

        return found;
    }

    bool Complains(StringView text) noexcept {
        const bool found = captured.error.View().Contains(text, StringComparison::CaseSensitive);
        if (!found) {
            Show();
        }

        return found;
    }

    void Show() noexcept {
        std::fprintf(stderr, "stdout: %.*s\nstderr: %.*s\n",
                     static_cast<int>(captured.out.ByteCount()), captured.out.View().Data(),
                     static_cast<int>(captured.error.ByteCount()), captured.error.View().Data());
    }

    // 대본의 줄 수다(헤더 빼고).
    usize Rows() const noexcept {
        return script.IsEmpty() ? 0 : script.Size() - 1;
    }

    // row번째 줄의 column 열이다.
    StringView Cell(usize row, StringView column) const noexcept {
        if (row + 1 >= script.Size()) {
            return MissingCell;
        }

        const CsvRow& header = script[0];
        for (usize index = 0; index < header.cells.Size(); ++index) {
            if (header.cells[index].View() == column && index < script[row + 1].cells.Size()) {
                return script[row + 1].cells[index].View();
            }
        }

        return MissingCell;
    }

    // dialogue 열이 text인 첫 줄이다(없으면 Rows()).
    usize RowOf(StringView text) const noexcept {
        usize row = 0;
        while (row < Rows() && !(Cell(row, "dialogue") == text)) {
            ++row;
        }

        return row;
    }

    // `Audio/<녹음 이름>.wav`다(prefix가 있으면 이름 앞에 붙인다).
    String Recording(usize row, StringView prefix = {}, StringView extension = ".wav") noexcept {
        StringBuilder<256> path(allocator);
        path.Append("Audio/").Append(prefix).Append(Cell(row, "recording")).Append(extension);
        CHECK(path.Status());
        String out(allocator);
        CHECK(out.TryAssign(path.View()));
        return out;
    }

    // `<folder>/<녹음 이름>`이다.
    String ClipPath(StringView folder, StringView recording) noexcept {
        StringBuilder<256> path(allocator);
        path.Append(folder).Append("/").Append(recording);
        CHECK(path.Status());
        String out(allocator);
        CHECK(out.TryAssign(path.View()));
        return out;
    }

    static bool Fill(DialogueContextMapping& context, const ContextSpec& spec) noexcept {
        if (!spec.speaker.IsNull() && !context.speaker.TryAssign(spec.speaker, "")) {
            return false;
        }

        for (const AssetId listener : {spec.firstTarget, spec.secondTarget}) {
            if (listener.IsNull()) {
                continue;
            }

            SoftObjectRef<DialogueVoice> target(context.targets.GetAllocator());
            if (!target.TryAssign(listener, "") || !context.targets.TryPushBack(Move(target))) {
                return false;
            }
        }

        if (spec.text != nullptr) {
            context.overrideText = true;
            context.text = spec.text->Clone();
        }

        return true;
    }

    // 쓴 대본을 script로 읽는다(BOM과 CRLF도 본다).
    bool LoadScript() noexcept {
        StringBuilder<256> path(allocator);
        path.Append(disk.root.Root()).Append("/Script.csv");
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxTestFileBytes, bytes,
                           existed) ||
            !existed) {
            return false;
        }

        const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
        const StringView mark("\xEF\xBB\xBF");
        if (!text.StartsWith(mark, StringComparison::CaseSensitive) ||
            !text.EndsWith("\r\n", StringComparison::CaseSensitive)) {
            return false;
        }

        const usize skip = mark.ByteCount();
        return TryParseCsv(text.SliceBytes(skip, text.ByteCount() - skip), script).IsOk();
    }

    SystemAllocator allocator;
    commandlet_test::CommandScene disk;
    SoundClipImporter importer;
    commandlet_host::AssetCommandContext context;
    commandlet_test::Captured captured;
    Array<CsvRow> script;
    bool ready = false;

private:
    char projectBuffer_[256] = {};
    FixedStringBuilder projectOption_{Span<char>(projectBuffer_)};
};

} // namespace rocks::dialogue_test
