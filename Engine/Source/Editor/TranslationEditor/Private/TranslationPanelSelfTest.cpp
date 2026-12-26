#include "TranslationEditing.h"
#include "TranslationEditorLog.h"
#include "TranslationListView.h"
#include "TranslationPanel.h"
#include "TranslationPanelIds.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Menus/MenuOutlineItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/PanelSelfCheckContext.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Platform/File.h>
#include <ToolElements/Controls/ActionButton.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

// 번역 패널의 셸 self-test다(Docs/Design/Localization 7.10절 "LZ18b 구현 규칙"). 셸이 패널을 열어
// 부르고 닫는다. 버려도 되는 프로젝트에 문구 파일을 만들어 고르고 고치고 저장한 뒤 지운다.
namespace rocks::editor {

namespace {

constexpr StringView TranslationsCaptureFileName = "Translations.ppm";
constexpr StringView TranslationsSavedCaptureFileName = "TranslationsSaved.ppm";
constexpr StringView TranslationsPickedCaptureFileName = "TranslationsPicked.ppm";

// 만드는 문구다. 언어는 엔진에 폴더가 없어도 되는 것이다.
constexpr StringView SelfTestCulture = "ko";
constexpr StringView SelfTestFile = "SelfTestGame.json5";
constexpr StringView SelfTestOpenKey = "SelfTestGame.Open";
// 도구 줄 Reload 단추의 문구다(엔진의 en/TranslationEditor.json5에 있다).
constexpr StringView SelfTestReloadKey = "TranslationEditor.Command.Reload";
constexpr float SelfTestHalf = 0.5f;
constexpr StringView SelfTestOpenTranslation = "\uC5F4\uAE30";
constexpr StringView SelfTestLocalizationFolder = "/Content/Localization";
constexpr StringView SelfTestSource =
    "{\n  format: 1,\n  culture: \"en\",\n  domain: \"SelfTestGame\",\n  texts: {\n"
    "    \"SelfTestGame.Close\": { source: \"Close\" },\n"
    "    \"SelfTestGame.Open\": { source: \"Open\", note: \"A button that opens a door\", "
    "maxChars: 12 },\n"
    "    \"SelfTestGame.Score\": { source: \"Score: {Score, number}\", args: { Score: \"number\" } "
    "},\n"
    "  },\n}\n";
constexpr StringView SelfTestTranslation =
    "{\n  format: 1,\n  culture: \"ko\",\n  domain: \"SelfTestGame\",\n  texts: {\n"
    "    \"SelfTestGame.Close\": { text: \"\uB2EB\uAE30\" },\n"
    "  },\n}\n";

// 실패한 검사를 Error로 남긴다.
struct TranslationCheckLog {
    bool passed = true;

    bool Expect(bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogTranslationEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    }
};

bool HasToolsEntry(Allocator& allocator, MenuRegistry& menus) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(ShellToolsMenuName, outline)) {
        return false;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.name == TranslationPanelId) {
            return true;
        }
    }

    return false;
}

// 검사가 만드는 문구 파일 둘이다. 만든 것만 지운다.
class SelfTestTexts {
public:
    SelfTestTexts(Allocator& allocator, StringView projectDirectory) noexcept
        : allocator_(allocator), root_(allocator), source_(allocator), translation_(allocator) {
        root_.Append(projectDirectory).Append(SelfTestLocalizationFolder);
        source_.Append(root_.View()).Append("/en");
        translation_.Append(root_.View()).Append("/").Append(SelfTestCulture);
    }

    ~SelfTestTexts() noexcept {
        Remove(translation_.View());
        Remove(source_.View());
    }

    SelfTestTexts(const SelfTestTexts&) = delete;
    SelfTestTexts& operator=(const SelfTestTexts&) = delete;

    bool Write() noexcept {
        return root_.Status() && source_.Status() && translation_.Status() &&
               WriteFile(source_.View(), SelfTestSource) &&
               WriteFile(translation_.View(), SelfTestTranslation);
    }

private:
    bool WriteFile(StringView folder, StringView text) noexcept {
        platform::FileSystem& files = platform::PhysicalFileSystem();
        return platform::MakeDirectoryTree(files, folder.Data(), folder.ByteCount()) &&
               WriteFileAtomically(files, allocator_, folder, SelfTestFile,
                                   Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()),
                                                     text.ByteCount()));
    }

    // 파일을 지우고, 비었으면 폴더도 지운다(프로젝트의 다른 파일이 있으면 폴더는 남는다).
    void Remove(StringView folder) noexcept {
        platform::FileSystem& files = platform::PhysicalFileSystem();
        StringBuilder<256> path(allocator_);
        path.Append(folder).Append("/").Append(SelfTestFile);
        if (path.Status()) {
            (void)files.Delete(path.View().Data(), path.View().ByteCount());
            (void)files.DeleteDirectory(folder.Data(), folder.ByteCount());
        }
    }

    Allocator& allocator_;
    StringBuilder<256> root_;
    StringBuilder<256> source_;
    StringBuilder<256> translation_;
};

} // namespace

bool TranslationPanel::SelfCheck(const PanelSelfCheckContext& context,
                                 MenuRegistry& menus) noexcept {
    TranslationCheckLog log;
    log.Expect(HasToolsEntry(allocator_, menus), "the Tools menu has the Translations entry");
    if (!log.Expect(stack_ && list_ && details_, "the Translations panel is built")) {
        return false;
    }

    log.Expect(!failed_, "the text files of the engine and the project can be read");
    log.Expect(editing_.Workspace().Cultures().IsEmpty() == !NoticeText().IsEmpty(),
               "the Translations panel shows a notice only when there is no language");
    // 사용자의 프로젝트에는 파일을 만들지 않는다.
    const bool edited =
        !context.scratchProject || (log.Expect(!projectDirectory_.IsEmpty(),
                                               "the Translations panel knows the open project") &&
                                    CheckEditing(context));
    return edited && log.passed;
}

bool TranslationPanel::PickReloadText(const PanelSelfCheckContext& context) noexcept {
    ui::Application* app = ui::Application::Find(*this);
    const auto bounds = reload_->GetGeometry().WindowBounds();
    if (app == nullptr || !bounds) {
        return false;
    }

    const Vec2 center = (bounds.Value().min + bounds.Value().max) * SelfTestHalf;
    if (!app->RoutePointer({ui::PointerEventType::Move, center})) {
        return false;
    }

    constexpr input::Key Held[] = {input::Key::LeftControl, input::Key::LeftAlt,
                                   input::Key::LeftShift, input::Key::K};
    for (const input::Key key : Held) {
        (void)app->RouteKey(0, input::InputEvent::KeyDown(key));
    }

    for (const input::Key key : Held) {
        (void)app->RouteKey(0, input::InputEvent::KeyUp(key));
    }

    // 고른 문구는 다음 셸 프레임이 넘긴다.
    if (!context.drawFrames.Execute()) {
        return false;
    }

    const usize row = editing_.Workspace().Find(SelfTestReloadKey);
    return row != IndexNone && editing_.SelectedRow() == row && details_->Screen() != nullptr;
}

bool TranslationPanel::CheckEditing(const PanelSelfCheckContext& context) noexcept {
    TranslationCheckLog log;
    {
        SelfTestTexts texts(allocator_, projectDirectory_.View());
        if (!log.Expect(texts.Write(), "the self-test text files can be written")) {
            return false;
        }

        Reload();
        const auto culture = CultureTag::Parse(SelfTestCulture);
        if (culture && editing_.Workspace().Culture() != culture.Value()) {
            (void)editing_.OpenCulture(culture.Value());
            Refresh();
        }

        const usize row = editing_.Workspace().Find(SelfTestOpenKey);
        if (log.Expect(row != IndexNone && editing_.IsWritable(row),
                       "the Translations panel lists the self-test text")) {
            (void)editing_.SetSearch("SelfTestGame");
            (void)editing_.Select(row);
            Refresh();
            list_->RevealSelected();
            (void)editing_.SetDraft(row, SelfTestOpenTranslation);
            details_->Refresh(Text());
            ShowDraft();
            log.Expect(details_->TranslationBox()->Editor().GetText() == SelfTestOpenTranslation,
                       "the translation box shows the edited text");
            if (context.capture.IsBound()) {
                log.Expect(context.capture.Execute(TranslationsCaptureFileName),
                           "the Translations panel is captured");
            }

            Execute(TranslationDetailsCommand::Save);
            const usize saved = editing_.Workspace().Find(SelfTestOpenKey);
            log.Expect(saved != IndexNone && !editing_.HasDraft(saved) &&
                           editing_.Workspace().Rows()[saved].state == TextSourceState::Translated,
                       "the edited translation is saved");
            if (context.capture.IsBound()) {
                log.Expect(context.capture.Execute(TranslationsSavedCaptureFileName),
                           "the saved translation is captured");
            }

            (void)editing_.SetSearch({});
        }

        // 키 보기는 개발 빌드에만 있다.
        if constexpr (!IsReleaseBuild) {
            if (context.drawFrames.IsBound()) {
                log.Expect(context.drawFrames.Execute() && PickReloadText(context),
                           "Ctrl+Alt+Shift+K over the Reload button shows its translation entry "
                           "and its screen");
                if (context.capture.IsBound()) {
                    log.Expect(context.capture.Execute(TranslationsPickedCaptureFileName),
                               "the picked text and its screen are captured");
                }

                (void)editing_.Select(IndexNone);
            }
        }
    }

    // 만든 파일을 지운 뒤의 모습으로 돌아간다.
    Reload();
    return log.Expect(!failed_ && editing_.Workspace().Find(SelfTestOpenKey) == IndexNone,
                      "the Translations panel reads the files again after they are removed") &&
           log.passed;
}

} // namespace rocks::editor
