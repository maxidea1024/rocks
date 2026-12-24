#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Meta/TypeSchema.h>
#include <SettingsEditor/SettingsSectionEditing.h>

namespace rocks {

class Allocator;
class ModuleLoader;

} // namespace rocks

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

class SettingsSession;
class SettingsSessionHost;

// 설정 세션 하나를 쥔 SettingsSectionEditing이다(Docs/Design/RocksStrata 31장 세부 17). host는 이
// 객체보다 오래 산다(SettingsEditor 모듈).
class SessionSectionEditing final : public SettingsSectionEditing {
public:
    SessionSectionEditing(Allocator& allocator, SettingsSessionHost& host) noexcept
        : allocator_(allocator), host_(host) {
    }

    ~SessionSectionEditing() noexcept override;

    SessionSectionEditing(const SessionSectionEditing&) = delete;
    SessionSectionEditing& operator=(const SessionSectionEditing&) = delete;

    // 세션을 쥐고 type 절을 연 것을 만든다. 오류: Acquire의 오류(host가 로그), 카탈로그에 없거나 열
    // 수 없는 절 NotFound(Warning), 할당 실패. 실패하면 세션을 쥐지 않는다.
    static Result<UniquePtr<SettingsSectionEditing>>
    Make(Allocator& allocator, SettingsSessionHost& host, config::ConfigContext& config,
         ModuleLoader& modules, TypeId type) noexcept;

    EditDocument& Document() noexcept override;
    EditCommands& Commands() noexcept override;

    ObjectHandle Object() const noexcept override {
        return object_;
    }

    InspectorEditGate& EditGate() noexcept override;
    bool CanWrite() const noexcept override;
    const void* Value() noexcept override;
    void Flush() noexcept override;
    Result<SharedPtr<ui::CommandList>>
    MakeUndoCommands(const EditorCommands* commands) noexcept override;

private:
    Allocator& allocator_;
    SettingsSessionHost& host_;
    SettingsSession* session_ = nullptr;
    ObjectHandle object_{};
};

} // namespace rocks::editor
