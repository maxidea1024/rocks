#pragma once

#include <EditorFramework/Commands/CommandSetToken.h>
#include <EditorFramework/Commands/EditorCommandSetItem.h>
#include <EditorFramework/Commands/EditorCommandsListener.h>

#include <Core/Containers/Array.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Text/String.h>
#include <UiFramework/Application/Commands.h>

namespace rocks::editor {

// 사용자 단축키 파일 이름이다(Docs/Design/RocksStrata 26장 STD87 — UE EditorKeyBindings.ini,
// 도구가 쓰는 JSON).
inline constexpr StringView KeyBindingsFileName = "EditorKeyBindings.json";
// 깨져 읽지 못한 파일을 남기는 이름이다(덮어쓰기 전 — 배치 파일과 같은 규칙, 20장).
inline constexpr StringView RejectedKeyBindingsFileName = "EditorKeyBindings.rejected.json";
// 읽을 단축키 파일 크기 상한이다(명령 수천 개의 덮어쓰기도 넉넉하다).
inline constexpr uint64 MaxKeyBindingsFileBytes = 4ull * 1024 * 1024;

// 에디터 명령 등록부다(Docs/Design/RocksStrata 26장 STD84 — UE FInputBindingManager와 binding
// context 목록). 셸과 기능 모듈의 명령 셋(ui::CommandSet — 정의·기본 단축키)을 이름으로 모으고
// 바인딩 관리자 하나(사용자 덮어쓰기·충돌 검사)를 쥔다. 사용자 파일을 켜면 읽어 덮어쓰기를 적용하고
// 바인딩이 바뀔 때마다 원자 교체로 쓴다(STD87). 셸 모듈 수명 객체가 쥐고 EditorShell::Commands()로
// 준다. 소유 스레드 전용이다.
//
// 사용 예(기능 모듈 Startup):
//   (void)commandSet_.Add(MyCommand, "Focus", "Focuses the selection", {.primary = {...}},
//                         "My Panel");
//   (void)commandSet_.SetParent(shell->Commands().FindSet(GenericCommandSetName));
//   auto token = shell->Commands().RegisterSet("MyModule.Panel", commandSet_, context.Lease());
//   token_ = Move(token.Value());     // Shutdown: token_.Reset();
//   auto list = SharedPtr<ui::CommandList>::TryMake(allocator, allocator, commandSet_,
//                                                   shell->Commands().Bindings());
class ROCKS_EDITORFRAMEWORK_API EditorCommands {
public:
    explicit EditorCommands(Allocator& allocator) noexcept;
    ~EditorCommands() noexcept;

    EditorCommands(const EditorCommands&) = delete;
    EditorCommands& operator=(const EditorCommands&) = delete;

    // 바인딩 관리자다(명령 목록·단축키 표가 빌린다 — 등록부 수명 동안 산다).
    ui::BindingManager& Bindings() noexcept {
        return bindings_;
    }

    const ui::BindingManager& Bindings() const noexcept {
        return bindings_;
    }

    // 명령 셋을 등록한다(STD84 — 바인딩 관리자 충돌 범위에도 든다). name은 문맥 이름(복사, 공백
    // 없음 — "Strata.Generic"), lease는 토큰이 남은 동안 그 모듈 코드를 보존한다. 오류: 이름이
    // 비었거나 공백을 품으면 InvalidArgument, 같은 이름이나 같은 셋이 이미 있으면 AlreadyExists,
    // 할당 실패.
    Result<CommandSetToken> RegisterSet(StringView name, const ui::CommandSet& set,
                                        ModuleLease lease = {}) noexcept;
    // 이름의 셋이다(없으면 null).
    const ui::CommandSet* FindSet(StringView name) const noexcept;
    // 등록 순서의 셋 목록이다.
    usize SetCount() const noexcept {
        return records_.Size();
    }

    EditorCommandSetItem SetAt(usize index) const noexcept;

    // 관찰자를 붙인다(같은 관찰자 두 번은 AlreadyExists). 관찰자는 RemoveListener나 등록부 소멸까지
    // 산다.
    Result<void> AddListener(EditorCommandsListener& listener) noexcept;
    void RemoveListener(EditorCommandsListener& listener) noexcept;

    // 사용자 파일을 켠다(STD87): directory/EditorKeyBindings.json을 읽어 덮어쓰기를 적용하고(없으면
    // 기본), 이후 바인딩이 바뀔 때마다 쓴다. 등록된 셋에 없는 명령의 항목은 Warning 뒤
    // 건너뛴다(BindingManager::Deserialize) — 모든 셋이 올라온 뒤 부른다. 읽지 못한
    // 파일(크기·권한)은 Warning 뒤 기본으로 두고 덮어쓰지 않는다(쓰기를 막는다). 깨진 파일은
    // rejected 이름으로 남긴 뒤 기본으로 두고 쓰기를 허용한다. 두 번 부르면 AlreadyExists, 그 밖은
    // 할당 오류다.
    Result<void> EnableFile(StringView directory) noexcept;
    // 지금 덮어쓰기를 파일에 쓴다(파일이 켜지지 않았으면 NotReady, 쓰기가 막혔으면 Unsupported,
    // 쓰기 실패는 Warning과 그 오류).
    Result<void> SaveFile() noexcept;
    // 파일을 켰는지다.
    bool IsFileEnabled() const noexcept {
        return fileEnabled_;
    }

private:
    friend class CommandSetToken;

    struct Record {
        uint64 handle = 0;
        String name;
        const ui::CommandSet* set = nullptr;
        ModuleLease lease;
    };

    void Release(uint64 handle) noexcept;
    // 관찰자마다 call(listener)을 부른다(할당하지 않는다 — 알림 안에서 뗀 칸은 비워 두고 바깥
    // 알림이 끝난 뒤 지운다, 알림 안에서 붙인 관찰자는 이번 알림을 받지 않는다).
    template <class Call>
    void NotifyListeners(const Call& call) noexcept;
    void NotifySetsChanged() noexcept;
    void OnBindingsChanged() noexcept;

    Allocator& allocator_;
    ui::BindingManager bindings_;
    Array<Record> records_;
    Array<EditorCommandsListener*> listeners_;
    String directory_;
    DelegateHandle changedHandle_{};
    uint64 nextHandle_ = 1;
    // 진행 중인 관찰자 알림 깊이다(0이 아니면 RemoveListener가 칸을 비우기만 한다).
    usize notifyDepth_ = 0;
    bool fileEnabled_ = false;
    // 읽지 못한 파일을 덮어쓰지 않는다(STD87).
    bool writeBlocked_ = false;
    // 파일을 읽어 적용하는 중이다(그 바뀜 알림은 쓰지 않는다 — 26.5절 3).
    bool loading_ = false;
};

} // namespace rocks::editor
