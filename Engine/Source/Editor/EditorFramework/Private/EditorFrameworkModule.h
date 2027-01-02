#pragma once

#include "Shell/ShellCommandSets.h"

#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorShellApi/EditorShell.h>
#include <ToolFontSet/ToolFontSet.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::graphics {

class Device;

} // namespace rocks::graphics

namespace rocks::editor {

class ShellSelfTestPlan;

// EditorFramework 모듈의 수명 객체이자 셸 구현이다(Docs/Design/RocksStrata 16.2·16.3절).
class EditorFrameworkModule final : public EditorShell {
public:
    EditorFrameworkModule() noexcept;

    // 자동 저장 설정(Editor branch Loading & Saving 절 — Docs/Design/RocksStrata 32장 STD140)을
    // 등록한다(HostSettings가 모듈 표 순서로 부른다 — 셸이 자동 저장을 소유한다).
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept;

    // 셸 명령 셋(Strata.Generic·Strata.MainFrame)을 올린다(기능 모듈 Startup보다 먼저 — 26장
    // 26.5절 1).
    Result<void> Startup(ModuleStartContext& context) noexcept override;
    void Shutdown() noexcept override;

    int32 RunShell(const EditorShellArgs& args) noexcept override;

    ShellExtensions& Extensions() noexcept override {
        return extensions_;
    }

    AssetKindRegistry& AssetKinds() noexcept override {
        return kinds_;
    }

    MenuRegistry& Menus() noexcept override {
        return menus_;
    }

    EditorCommands& Commands() noexcept override {
        return commands_;
    }

    EditorNotifications& Notifications() noexcept override {
        return notifications_;
    }

    EditorWorldServices& WorldServices() noexcept override {
        return worldServices_;
    }

    Result<void> CollectCommandlets(Array<StringView>& out) const noexcept override;

    bool CommandletNeedsScene(StringView name) const noexcept override {
        return extensions_.CommandletNeedsScene(name);
    }

    bool CommandletStopsOnRequest(StringView name) const noexcept override {
        return extensions_.CommandletStopsOnRequest(name);
    }

    Result<int32> RunCommandlet(const ShellCommandletArgs& args,
                                CommandletOutput& output) noexcept override;

private:
    // RunShell이 만든 장치 위에서 렌더 lane을 열고 셸(주 창 또는 홈 창)을 끝까지 돌린다. 돌아올 때
    // lane과 렌더러 자원이 모두 닫혀 있다 — RunShell이 그 뒤 장치 검증 오류를 센다.
    // selfTestPlan은 셸 self-test가 돌 검사다(다른 실행과 홈 창 self-test는 null).
    int32 RunOnDevice(const EditorShellArgs& args, graphics::Device& device,
                      ShellSelfTestPlan* selfTestPlan) noexcept;

    // 셸 글꼴 묶음이다. 셸을 다시 실행해도 파일을 다시 읽지 않게 모듈이 쥔다(16.4절).
    UniquePtr<ui::ToolFontSet> fonts_;
    // 확장 등록부의 allocator다(모듈 수명 — 셸 실행 전에 등록된다).
    SystemAllocator allocator_;
    // 기능 모듈의 패널 확장 등록부다(22.2절 STD46 — 기능 모듈이 이 모듈 시작 뒤 Startup에서
    // 등록하고 이 모듈보다 먼저 내려가며 놓는다).
    ShellExtensions extensions_;
    // 에셋 여는 쪽 등록부다(24장 STD62 — 셸 실행이 LevelAsset을 등록하고 끝날 때 놓는다, 기능
    // 모듈은 Startup에서 등록하고 Shutdown에서 놓는다).
    AssetKindRegistry kinds_;
    // 메뉴 등록부다(25장 — 셸 실행이 주 메뉴를 등록하고 끝날 때 놓는다, 기능 모듈은 Startup에서
    // 더하고 Shutdown에서 놓는다).
    MenuRegistry menus_;
    // 명령 등록부와 셸 명령 셋이다(26장 STD84·STD85 — 셋 등록이 등록부보다 먼저 놓인다).
    EditorCommands commands_;
    ShellCommandSets shellCommands_;
    // 셸 알림 서비스다(27장 STD93 — 셸 실행이 주 창 목록을 달고 끝날 때 뗀다).
    EditorNotifications notifications_;
    // 편집 World 서비스 목록이다(40.16절 4 — 셸 실행이 레벨 세션 설정에 넣는다, 기능 모듈은
    // Startup에서 등록하고 Shutdown에서 놓는다).
    EditorWorldServices worldServices_;
};

} // namespace rocks::editor
