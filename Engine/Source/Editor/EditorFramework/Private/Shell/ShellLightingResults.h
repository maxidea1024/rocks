#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Text/String.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>
#include <IgnisCore/IgnisDiagnosticSeverity.h>
#include <Object/AssetId.h>

namespace rocks {

struct BakeDiagnostic;
struct LightBakeOutcome;

} // namespace rocks

namespace rocks::editor {

class AssetKindRegistry;
class EditorAssetSession;
class EditorLevelSession;

// Message Log의 조명 굽기 분류 id다(UE FMessageLog("LightingResults")).
inline constexpr StringView LightingResultsLogId = "LightingResults";

// 마지막 조명 굽기의 결과 목록이다(Docs/Design/Ignis 14.16.7절): 진단을 Error, Warning, Info 순으로
// 보이고, 물체를 누르면 고르고 화면을 옮기며, 에셋을 누르면 에셋 창을 연다. 이름과 문구는 채울 때의
// 것을 간직하고, 열 때는 id로 다시 찾는다.
//
// 예:
//   ShellLightingResults results(allocator, levels, assets, kinds);
//   (void)messageLogs.Register(LightingResultsLogId, ShellLightingResults::DisplayName(), results);
//   results.Start();                         // 굽기 시작
//   results.Finish(session.Outcome());       // 굽기 끝
//
// 수명: levels·assets·kinds는 이 객체보다 오래 산다. 등록부에서 먼저 뺀다. UI 스레드 전용이다.
class ShellLightingResults final : public MessageLogListing {
public:
    ShellLightingResults(Allocator& allocator, EditorLevelSession& levels,
                         EditorAssetSession& assets, AssetKindRegistry& kinds) noexcept;

    ShellLightingResults(const ShellLightingResults&) = delete;
    ShellLightingResults& operator=(const ShellLightingResults&) = delete;

    // 범주 목록의 표시 이름이다("Lighting Results").
    static Text DisplayName() noexcept;

    // 목록을 비우고 굽는 중이라고 보인다.
    void Start() noexcept;

    // 굽는 동안 고친 장면을 구울 수 없는 까닭을 보인다(14.20.9절). 앞의 줄을 대신한다. 보이던 것과
    // 같으면 목록은 그대로다. 풀리면 Start로 비운다.
    void ShowBlocked(Span<const BakeDiagnostic> diagnostics, ErrorCode error) noexcept;

    // 끝난 굽기의 진단과 다시 구워야 하는 Level을 넣는다. 메모리가 모자라면 넣은 데까지만 보이고
    // Warning을 남긴다.
    void Finish(const LightBakeOutcome& outcome) noexcept;

    // Error와 Warning의 수다(알림에 링크를 달지 정한다).
    uint32 ProblemCount() const noexcept {
        return problems_;
    }

    // World Settings 창을 여는 동작이다. WorldSettings는 고를 수 없는 Actor라, 그것을 가리키는 줄은
    // 이 동작으로 연다. 없으면 그 줄은 열 수 없다. 비우면 뗀다.
    void SetWorldSettingsOpener(Delegate<void()>&& opener) noexcept {
        worldSettingsOpener_ = Move(opener);
        ++version_;
    }

    uint64 Version() const noexcept override {
        return version_;
    }

    usize Count() const noexcept override {
        return messages_.Size();
    }

    MessageLogMessageView At(usize index) const noexcept override;
    Result<void> AppendCopyText(usize index, StringBuilderBase& out) const noexcept override;
    Text StatusText() const noexcept override;
    bool AllowsClear() const noexcept override {
        return true;
    }

    void Clear() noexcept override;
    bool CanOpen(usize index) const noexcept override;
    void Open(usize index) noexcept override;
    Text OpenLabel(usize index) const noexcept override;

private:
    struct Message {
        bool operator==(const Message& other) const noexcept;

        explicit Message(Allocator& allocator) noexcept
            : code(allocator), text(allocator), location(allocator) {
        }

        MessageLogSeverity severity = MessageLogSeverity::Info;
        String code;
        String text;
        // 물체나 에셋의 이름이다.
        String location;
        // 물체의 World 안 Entity ID다. 없으면 빈 Guid다.
        Guid entity;
        AssetId asset;
        // entity가 WorldSettings다.
        bool isWorldSettings = false;
    };

    Result<void> AddOutcome(const LightBakeOutcome& outcome) noexcept;
    Result<void> AddBlocked(Span<const BakeDiagnostic> diagnostics, ErrorCode error) noexcept;
    // 심각도가 severity인 진단만 넣는다.
    Result<void> AddDiagnostics(Span<const BakeDiagnostic> diagnostics,
                                IgnisDiagnosticSeverity severity) noexcept;
    Result<void> AddDiagnostic(const BakeDiagnostic& diagnostic) noexcept;
    Result<void> AddStaleLevel(AssetId level) noexcept;
    // 위치 칸의 이름을 정하고 목록에 넣는다.
    Result<void> Add(Message&& message, const Text& text) noexcept;
    // Actor의 이름이다. 없으면 id다.
    Result<void> NameObject(const Guid& entity, StringView subPath, String& out) const noexcept;
    Result<void> NameAsset(AssetId asset, String& out) const noexcept;
    bool IsWorldSettings(const Guid& entity) const noexcept;
    void OpenObject(const Message& message) noexcept;
    void OpenAsset(const Message& message) noexcept;
    void ReportIncomplete(ErrorCode error) noexcept;

    Allocator& allocator_;
    EditorLevelSession& levels_;
    EditorAssetSession& assets_;
    AssetKindRegistry& kinds_;
    Array<Message> messages_;
    Delegate<void()> worldSettingsOpener_;
    uint64 version_ = 1;
    uint32 problems_ = 0;
    bool isBuilding_ = false;
};

} // namespace rocks::editor
