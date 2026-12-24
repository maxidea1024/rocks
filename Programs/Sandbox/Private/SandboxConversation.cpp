#include "SandboxConversation.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAudio/SubtitleWorldSubsystem.h>
#include <InputActions/InputContext.generated.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiConversationSample/ChatScreen.generated.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiConversationSample/ConversationScript.generated.h>
#include <UiConversationSample/DialogueScreen.generated.h>
#include <UiScreens/ScreenStackWidget.generated.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/EditableTextWidget.generated.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr LogCategory LogSandboxConversation{"Sandbox.Conversation"};

// 대본·입력 context 동기 로드 위치 이름이다(AssetManager::LoadBlocking site).
constexpr const char SandboxConversationLoadSite[] = "Sandbox conversation sample";
// 화면 객체 이름이다(HUD 화면 스택 아래).
constexpr StringView SandboxConversationScreenName = "Conversation";
// 채팅 입력란에 미리 써 둔 글자다(패드만으로 보내 볼 수 있게).
constexpr StringView SandboxChatDraft = "On my way!";

} // namespace

SandboxConversationKind ParseSandboxConversation(StringView value) noexcept {
    if (value == "dialogue") {
        return SandboxConversationKind::Dialogue;
    }

    if (value == "chat") {
        return SandboxConversationKind::Chat;
    }

    return value == "subtitles" ? SandboxConversationKind::Subtitles
                                : SandboxConversationKind::None;
}

SandboxConversation::SandboxConversation(Allocator& allocator) noexcept : allocator_(allocator) {
}

SandboxConversation::~SandboxConversation() noexcept = default;

Result<void> SandboxConversation::Prepare(AssetManager& manager,
                                          SandboxConversationKind kind) noexcept {
    manager_ = &manager;
    if (kind == SandboxConversationKind::Chat) {
        if (auto compiled = CompileScreen(manager, SandboxChatScreenPath); !compiled) {
            return compiled;
        }
    }

    if (kind == SandboxConversationKind::Dialogue) {
        if (auto compiled = CompileScreen(manager, SandboxDialogueScreenPath); !compiled) {
            return compiled;
        }

        auto script = manager.FindByPath(SandboxDialogueScriptPath);
        if (!script) {
            Log::Error(LogSandboxConversation,
                       "--conversation needs {Path} in the cook (write it with "
                       "ui-conversation-content and cook again)",
                       SandboxDialogueScriptPath);
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        auto lines = Load(manager, script.Value(),
                          GeneratedType<conversation_sample::ConversationScript>::Id(), "script");
        if (!lines) {
            return Result<void>::Failure(lines.Error());
        }

        auto context = Load(manager, AssetId{conversation_sample::ConversationInputContextId},
                            GeneratedType<input::InputContext>::Id(), "input context");
        if (!context) {
            return Result<void>::Failure(context.Error());
        }

        scriptLease_ = Move(lines.Value());
        contextLease_ = Move(context.Value());
    }

    kind_ = kind;
    return Result<void>::Success();
}

Result<void> SandboxConversation::CompileScreen(AssetManager& manager, StringView path) noexcept {
    auto screen = manager.FindByPath(path);
    if (!screen) {
        Log::Error(LogSandboxConversation,
                   "--conversation needs {Path} in the cook (write it with "
                   "ui-conversation-content and cook again)",
                   path);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 엔트리 에셋과 스타일 시트까지 풀어야 하므로 라이브러리로 만든다. template이 그래프 byte를
    // 쥐므로 라이브러리와 소스는 여기서 끝난다.
    ui::AssetManagerWidgetAssetSource source(manager);
    ui::WidgetTemplateLibrary library(source, allocator_);
    ui::WidgetCompileDiagnostic why(allocator_);
    auto compiled = library.FindOrCompile(screen.Value(), &why);
    if (!compiled) {
        Log::Error(LogSandboxConversation, "{Path} could not be compiled: {Error} ({Why})", path,
                   ErrorCodeName(compiled.Error()), ui::WidgetCompileDiagnosticName(why.code));
        return Result<void>::Failure(compiled.Error());
    }

    template_ = Move(compiled.Value());
    return Result<void>::Success();
}

Result<AssetLease> SandboxConversation::Load(AssetManager& manager, AssetId asset, TypeId type,
                                             const char* what) noexcept {
    AssetRequest request;
    request.id = asset;
    request.expectedType = type;
    auto lease = manager.LoadBlocking(request, SandboxConversationLoadSite);
    if (!lease) {
        Log::Error(LogSandboxConversation, "The conversation {What} could not be loaded: {Error}",
                   what, ErrorCodeName(lease.Error()));
    }

    return lease;
}

Result<void> SandboxConversation::Open(ObjectRegistry& objects, ObjectHandle stack,
                                       World& world) noexcept {
    if (kind_ == SandboxConversationKind::None) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (opened_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (kind_ == SandboxConversationKind::Subtitles) {
        auto* subtitles = world.GetSubsystem<SubtitleWorldSubsystem>();
        auto played = subtitles != nullptr ? reel_.Play(*subtitles)
                                           : Result<void>::Failure(ErrorCode::NotFound);
        opened_ = static_cast<bool>(played);
        return played;
    }

    ObjectAccessScope scope(objects.OwnerAccess());
    auto made = template_->Instantiate(objects, stack, SandboxConversationScreenName);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    screen_ = Move(made.Value());
    opened_ = true;
    // 화면에 올리기 전에 내용을 채우므로 트리를 먼저 초기화한다(올릴 때 다시 하지 않는다).
    {
        auto screen =
            objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), screen_.Handle());
        auto ready = screen ? screen.Value().Get().Value()->Initialize(objects)
                            : Result<void>::Failure(screen.Error());
        if (!ready) {
            return ready;
        }
    }

    if (auto filled =
            kind_ == SandboxConversationKind::Dialogue ? StartDialogue(objects) : FillChat(objects);
        !filled) {
        return filled;
    }

    auto screens = objects.ResolveForWrite<ui::ScreenStackWidget>(objects.OwnerAccess(), stack);
    return screens ? screens.Value().Get().Value()->PushScreen(screen_.Handle())
                   : Result<void>::Failure(screens.Error());
}

Result<void> SandboxConversation::StartDialogue(ObjectRegistry& objects) noexcept {
    // 대본은 에셋 Registry의 객체라 그 접근 범위에서 풀고, 화면은 게임 Registry의 접근 범위를 안에
    // 겹쳐 연 뒤 쓴다(빌림은 자기 Registry의 범위에서만 열린다). 화면이 대본 사본을 쥔다.
    Result<void> started = Result<void>::Failure(ErrorCode::NotFound);
    auto entered = manager_->With(scriptLease_, [&](ObjectHandle object) noexcept {
        ObjectRegistry& assets = manager_->Registry();
        auto script =
            assets.Resolve<conversation_sample::ConversationScript>(assets.OwnerAccess(), object);
        if (!script) {
            started = Result<void>::Failure(script.Error());
            return;
        }

        const conversation_sample::ConversationScript& lines = *script.Value().Get().Value();
        ObjectAccessScope scope(objects.OwnerAccess());
        auto screen = objects.ResolveForWrite<conversation_sample::DialogueScreen>(
            objects.OwnerAccess(), screen_.Handle());
        started = screen ? screen.Value().Get().Value()->Start(lines)
                         : Result<void>::Failure(screen.Error());
    });
    return entered ? Move(started) : Result<void>::Failure(entered.Error());
}

Result<void> SandboxConversation::FillChat(ObjectRegistry& objects) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto screen =
        objects.ResolveForWrite<conversation_sample::ChatScreen>(access, screen_.Handle());
    if (!screen) {
        return Result<void>::Failure(screen.Error());
    }

    struct Received {
        TextLiteral speaker;
        StringView body;
    };

    // 두 줄로 접히는 글자와 태그처럼 보이는 글자(그대로 보여야 한다)를 섞는다.
    const Received lines[] = {
        {Loc("Sandbox.Conversation.Mira", "Mira"), "Is everyone at the north gate?"},
        {Loc("Sandbox.Conversation.Tobin", "Tobin"),
         "Almost. The bridge is out, so I am taking the long way around the mill. Please keep the "
         "gate open until the second bell, and tell the guard that I am carrying the lanterns."},
        {Loc("Sandbox.Conversation.Mira", "Mira"),
         "If the bridge is out, take the <em>river road</>."}};
    conversation_sample::ChatScreen& chat = *screen.Value().Get().Value();
    for (const Received& line : lines) {
        if (auto added = chat.AddMessage(line.speaker, line.body); !added) {
            return added;
        }
    }

    auto tree = objects.Resolve<ui::WidgetTree>(access, chat.Tree());
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto input =
        tree.Value().Get().Value()->FindWidget(objects, conversation_sample::ChatInputName);
    auto editor = input ? objects.ResolveForWrite<ui::EditableTextWidget>(access, input.Value())
                        : Result<Borrow<ui::EditableTextWidget>>::Failure(input.Error());
    return editor ? editor.Value().Get().Value()->SetText(SandboxChatDraft)
                  : Result<void>::Failure(editor.Error());
}

void SandboxConversation::Update(World& world) noexcept {
    if (kind_ != SandboxConversationKind::Subtitles || !opened_) {
        return;
    }

    if (auto* subtitles = world.GetSubsystem<SubtitleWorldSubsystem>()) {
        reel_.Observe(*subtitles);
    }
}

usize SandboxConversation::ActionCount() const noexcept {
    return kind_ == SandboxConversationKind::Dialogue ? 2 : 1;
}

void SandboxConversation::Release(ObjectRegistry& objects) noexcept {
    if (!screen_.Handle().IsNull()) {
        ObjectAccessScope scope(objects.OwnerAccess());
        auto widget =
            objects.ResolveForWrite<ui::UserWidget>(objects.OwnerAccess(), screen_.Handle());
        if (widget) {
            widget.Value().Get().Value()->ReleaseElements();
        }
    }

    screen_.Reset();
    template_ = {};
    scriptLease_ = AssetLease{};
    contextLease_ = AssetLease{};
    manager_ = nullptr;
    kind_ = SandboxConversationKind::None;
    opened_ = false;
}

} // namespace sandbox
