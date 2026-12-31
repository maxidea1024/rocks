#pragma once

#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../Private/FontBakeDocument.h"
#include "../Private/FontBaking.h"
#include "PrebakedWindowBench.h"

#include <Base/Compiler.h>
#include <AssetDatabase/ImportRecord.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorFont/FontBakeSettings.generated.h>
#include <EditorFramework/Shell/AssetWindowReimport.h>
#include <Object/PropertyPath.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiFramework/Controls/Button.h>

// 다시 굽는 시험이 함께 쓰는 장면이다(Docs/Design/Font 17.6·17.14절 9): 굽기 설정의 문서를 격자처럼
// 명령으로 고치고, 창의 재임포트는 셸 없이 세션으로 바로 한다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::font_test {

// 편집기 모듈의 타입(굽기 설정)을 modules에 올린다. Font의 타입을 먼저 올린다.
bool RegisterFontEditorTypes(ModuleRegistration& modules) noexcept;

// 굽기 설정의 지금 값이다.
inline const PrebakedFontImportOptions& BakeOptions(editor::FontBakeDocument& settings) noexcept {
    const auto* const object = asset_test::Pointer<editor::FontBakeSettings>(
        settings.Document().History().Registry(), settings.Settings());
    CHECK(object != nullptr);
    return object->options;
}

// 격자처럼 명령으로 옵션 하나를 고친다. path는 "options.height" 같은 경로다.
inline bool SetBakeOption(editor::FontBakeDocument& settings, StringView path,
                          const FieldValue& value) noexcept {
    editor::EditDocument& document = settings.Document();
    const editor::TransactionHistory& history = document.History();
    PropertyPathBuffer parsed;
    if (!ParsePropertyPath(history.Registry(), history.Access(), settings.Settings(), path,
                           parsed)) {
        return false;
    }

    const ObjectHandle targets[] = {settings.Settings()};
    return settings.Commands()
        .SetProperty({.document = document.Id(), .expectedRevision = document.Revision()}, targets,
                     parsed.View(), value)
        .IsSuccess();
}

inline bool SetBakeInteger(editor::FontBakeDocument& settings, Allocator& allocator,
                           StringView path, int64 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return SetBakeOption(settings, path, value);
}

inline bool SetBakeBool(editor::FontBakeDocument& settings, Allocator& allocator, StringView path,
                        bool on) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = on;
    return SetBakeOption(settings, path, value);
}

// 글꼴의 임포트 기록이다. 없으면 실패다.
inline Result<ImportRecord> RecordOf(FontBench& font) noexcept {
    const EditorPackageInfo* const info = font.Packages().Find(font.asset);
    return info != nullptr
               ? ReadImportRecord(font.faces.allocator, info->id, info->importRecord.View())
               : Result<ImportRecord>::Failure(ErrorCode::NotFound);
}

// 창의 재임포트다. 진행 창과 알림 없이 세션으로 바로 임포트하고 부른 수를 적는다.
class SessionReimport final : public editor::AssetWindowReimport {
public:
    explicit SessionReimport(FontBench& font) noexcept
        : font_(font), lastSource(font.faces.allocator) {
    }

    bool CanReimport() const noexcept override {
        return !busy;
    }

    bool IsBusy() const noexcept override {
        return busy;
    }

    Result<void> Request(editor::AssetReimportMode mode,
                         DoneCallback&& done = {}) noexcept override {
        CHECK(mode == editor::AssetReimportMode::Recorded);
        ++requests;
        Run({});
        (void)done.ExecuteIfBound(last == ErrorCode::None);
        return Result<void>::Success();
    }

    Result<void> Import(const editor::AssetWindowImport& import,
                        DoneCallback&& done = {}) noexcept override {
        ++imports;
        CHECK(lastSource.TryAssign(import.source));
        Run(import);
        (void)done.ExecuteIfBound(last == ErrorCode::None);
        return Result<void>::Success();
    }

    Result<void> SourceFile(String& out, bool& exists) const noexcept override {
        exists = sourceExists;
        const String path = font_.faces.scene.SourcePath("Title.ttf");
        return out.TryAssign(path.View());
    }

private:
    FontBench& font_;

    void Run(const editor::AssetWindowImport& import) noexcept {
        const auto done = font_.faces.Session().ReimportOpen(
            TitleFontPath, import.source, import.options, import.change, font_.faces.editing,
            font_.faces.report);
        last = done ? ErrorCode::None : done.Error();
    }

public:
    // 마지막 Import가 받은 새 원본이다(기록된 원본이면 빈 글).
    String lastSource;
    ErrorCode last = ErrorCode::None;
    int requests = 0;
    int imports = 0;
    bool busy = false;
    bool sourceExists = true;
};

// 재임포트와 대화상자가 있는 Prebaked 글꼴의 창이다.
struct BakingBench {
    BakingBench(AssetEnv& env, const char* projectTag, const char* engineTag) noexcept
        : at(env, projectTag, engineTag), reimport(at.baked.font), dialogApp(env.allocator) {
        auto made = SharedPtr<ui::FakeModalService>::TryMake(env.allocator, env.allocator, at.app,
                                                             dialogApp);
        if (!at.ready || !made || !RegisterFontEditorTypes(env.modules)) {
            return;
        }

        modals = Move(made.Value());
        at.editorArgs.reimport = &reimport;
        ready = at.app.SetModalWindowService(modals) && dialogApp.SetModalWindowService(modals) &&
                Rebuild();
    }

    ~BakingBench() noexcept {
        at.window->Release();
        dialogApp.SetRoot({});
        dialogApp.Shutdown();
    }

    // 셸처럼 창의 내용을 지금 종류로 다시 만든다.
    bool Rebuild() noexcept {
        at.window->Release();
        return at.Build() && at.Show();
    }

    editor::FontBaking& Baking() noexcept {
        return *at.window->Baking();
    }

    editor::FontBakeDialog& Dialog() noexcept {
        return *Baking().Dialog();
    }

    // 묻는 창이 열려 있는지다.
    bool Asks() const noexcept {
        return modals->open != 0 &&
               ui::ElementCast<ui::MessageDialog>(dialogApp.GetRoot().Get()) != nullptr;
    }

    // 묻는 창의 단추를 누른다. Yes가 0, No가 1이다.
    bool Answer(usize button) noexcept {
        // 답이 다음 창을 열면 이 창은 바로 뿌리에서 빠진다.
        const SharedPtr<ui::Element> root = dialogApp.GetRoot();
        auto* const dialog = ui::ElementCast<ui::MessageDialog>(root.Get());
        const bool pressed = modals->open != 0 && dialog != nullptr && dialog->PressButton(button);
        modals->Flush();
        return pressed;
    }

    // 굽기 설정 창의 단추를 누른다.
    bool Press(int32 button) noexcept {
        const SharedPtr<ui::Element> root = dialogApp.GetRoot();
        const bool pressed =
            static_cast<bool>(Dialog().Dialog()->PressButton(static_cast<usize>(button)));
        modals->Flush();
        return pressed;
    }

    bool CanPressBake() noexcept {
        return Dialog().Dialog()->ButtonAt(editor::FontBakeDialog::BakeButton)->IsEnabled();
    }

    PrebakedWindowBench at;
    SessionReimport reimport;
    ui::Application dialogApp;
    SharedPtr<ui::FakeModalService> modals;
    bool ready = false;
};

} // namespace rocks::font_test

#endif // ROCKS_WITH_EDITOR_DATA
