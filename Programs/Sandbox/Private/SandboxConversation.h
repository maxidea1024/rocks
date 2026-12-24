#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <UiConversationSample/SubtitleReel.h>
#include <UiWidget/Core/UserWidget.h>

namespace rocks {

class ObjectRegistry;
class World;

} // namespace rocks

namespace rocks::ui {

class WidgetTemplate;

} // namespace rocks::ui

namespace sandbox {

using namespace rocks;

// 대화 견본의 에셋 경로다(UiConversationSampleTools ConversationSampleAssets.h와 같다 — Sandbox는
// 에셋을 쓰는 Developer 모듈을 링크하지 않는다).
inline constexpr StringView SandboxDialogueScreenPath = "/Game/Ui/W_Conversation";
inline constexpr StringView SandboxDialogueScriptPath = "/Game/Ui/CS_ConversationSample";
inline constexpr StringView SandboxChatScreenPath = "/Game/Ui/W_Chat";

// `--conversation=<값>`이 여는 견본이다.
enum class SandboxConversationKind : uint8 {
    None,
    // 대화 화면(dialogue)이다.
    Dialogue,
    // 채팅 화면(chat)이다.
    Chat,
    // 이어지는 자막(subtitles)이다.
    Subtitles,
};

// `dialogue`·`chat`·`subtitles`를 읽는다. 다른 값이면 None이다.
SandboxConversationKind ParseSandboxConversation(StringView value) noexcept;

// Sandbox HUD 위에 여는 대화·채팅·자막 견본이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.09-Uh4Design.ko.md 53.9.5절 18항). 쿠킹된 화면 에셋을 미리 Compile하고, 대화는 대본과 입력
// context도 읽어 둔다. 채팅은 받은 줄 몇 개와 쓰다 만 글자로 시작한다. 자막은 화면을 올리지 않고
// World의 자막 목록에 넣는다(그리기는 SubtitleUi).
//
// 사용 예(SandboxGameHud):
//   auto ready = conversation.Prepare(manager, SandboxConversationKind::Dialogue);  // 프레임 밖
//   ...
//   (void)conversation.Open(objects, screensHandle, world);
//   ...
//   conversation.Update(world);           // 프레임마다 — 바뀐 자막을 로그로 남긴다
//   conversation.Release(objects);        // HUD를 뗀 뒤, HUD 트리를 놓기 전
//
// 수명: manager는 Release까지, objects(엔진 Registry)는 이 객체보다 오래 산다. 스레드: 게임 lane.
class SandboxConversation {
public:
    explicit SandboxConversation(Allocator& allocator) noexcept;
    ~SandboxConversation() noexcept;
    SandboxConversation(const SandboxConversation&) = delete;
    SandboxConversation& operator=(const SandboxConversation&) = delete;

    // kind에 필요한 에셋을 읽는다. 오류(Error 로그와 함께): 쿠킹에 견본이 없으면 NotFound, 로드·
    // Compile의 오류. 프레임 실행 중에는 부르지 않는다(동기 로드 — AssetManager::LoadBlocking).
    Result<void> Prepare(AssetManager& manager, SandboxConversationKind kind) noexcept;

    // 준비한 견본이다(준비 전이면 None).
    SandboxConversationKind Kind() const noexcept {
        return kind_;
    }

    // 견본을 연다. 화면은 stack(ScreenStackWidget)을 바깥 객체로 만들어 그 트리의 글꼴 서비스와
    // 플레이어를 쓴다. 오류: 준비 전 NotReady, 이미 열었으면 AlreadyExists, 만들기·올리기·자막
    // 띄우기의 오류.
    Result<void> Open(ObjectRegistry& objects, ObjectHandle stack, World& world) noexcept;

    // 자막 견본이 보이는 줄의 바뀜을 로그로 남긴다. 다른 견본이면 아무 일도 하지 않는다.
    void Update(World& world) noexcept;

    // 만든 화면이다(연 적이 없거나 자막이면 빈 handle).
    ObjectHandle Screen() const noexcept {
        return screen_.Handle();
    }

    // 화면이 활성인 동안 키보드 동작 표시줄의 항목 수다(대화는 계속·뒤로, 채팅은 뒤로).
    usize ActionCount() const noexcept;

    // 만든 화면과 잡은 에셋을 놓는다(두 번 불러도 된다).
    void Release(ObjectRegistry& objects) noexcept;

private:
    Result<void> CompileScreen(AssetManager& manager, StringView path) noexcept;
    Result<AssetLease> Load(AssetManager& manager, AssetId asset, TypeId type,
                            const char* what) noexcept;
    Result<void> StartDialogue(ObjectRegistry& objects) noexcept;
    Result<void> FillChat(ObjectRegistry& objects) noexcept;

    Allocator& allocator_;
    AssetManager* manager_ = nullptr;
    SandboxConversationKind kind_ = SandboxConversationKind::None;
    SharedPtr<const ui::WidgetTemplate> template_;
    // 대본과, 화면이 활성인 동안 플레이어에 넣는 입력 context다(Screen::SetInputMapping은 로드하지
    // 않는다).
    AssetLease scriptLease_;
    AssetLease contextLease_;
    RootRef<ui::UserWidget> screen_;
    conversation_sample::SubtitleReel reel_;
    bool opened_ = false;
};

} // namespace sandbox
