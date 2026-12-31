#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks::ui {
class CustomDialog;
class Element;
class TextShaper;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetEditing;

// 끊긴 참조 물음의 단추 번호다(CustomDialog 결과·단추 순서 — self-test도 이 번호로 누른다).
enum class MissingReferencesButton : uint8 {
    Remove,
    Cancel
};

// 물음의 참조 한 줄이다.
struct MissingReferenceRow {
    AssetId target{};
    // 참조를 담은 칸의 도구 경로다(`slots[2].material`). 알 수 없으면 빈다.
    String location;
    // 창에 보이는 이름이다(`Slots[2].Material`).
    Text shownLocation{};
    // 대상 클래스의 표시 이름이다. 등록되지 않은 타입이면 빈다.
    Text type{};
    // 비운 채로 저장할 수 없는 칸이다.
    bool isRequired = false;
};

// 물음에 보이는 에셋 하나다.
struct MissingReferenceAsset {
    AssetId id{};
    String path;
    Array<MissingReferenceRow> rows;
};

// `Remove and Save`의 답이다. 부르는 동안만 유효하다.
struct MissingReferencesAnswer {
    // 다시 저장할 에셋이다(물은 순서). 비운 채로 저장할 수 없는 것과 그 사이 닫힌 것은 빠진다.
    Span<const AssetId> assets;
    // 보인 대상이다. EditorSaveOptions::approvedDrops에 넘긴다.
    Span<const EditorApprovedDrop> drops;
    // 비운 채로 저장할 수 없어 빠진 에셋이 없는지다. 거짓이면 저장에 이어질 일을 하지 않는다.
    bool isComplete = true;
};

// 끊긴 참조 때문에 저장이 거부된 에셋을 묻는 창이다(Docs/Design/RocksStrata 60장). 대상을 찾지 못한
// 참조를 에셋마다 보이고, 비우고 저장할지 묻는다. 창은 하나다.
//
// 사용 예:
//   ShellMissingReferences missing(allocator, assetEditing, shaper);
//   if (!saved && missing.IsRefusal(failure)) {
//       (void)missing.Ask(*anchor, {&id, 1}, ShellMissingReferences::SaveCallback::CreateLambda(
//           [this](const MissingReferencesAnswer& answer) noexcept { SaveAgain(answer); }), {});
//   }
//
// 수명: 에셋 편집 세션은 이 객체보다 오래 산다. 콜백이 잡은 것은 답이 올 때나 CloseQuestion까지
// 산다. UI 스레드 전용이다.
class ShellMissingReferences final {
public:
    using SaveCallback = Delegate<void(const MissingReferencesAnswer&)>;
    using CancelCallback = Delegate<void()>;

    ShellMissingReferences(Allocator& allocator, ShellAssetEditing& editing,
                           SharedPtr<ui::TextShaper> shaper) noexcept;
    ~ShellMissingReferences() noexcept;

    ShellMissingReferences(const ShellMissingReferences&) = delete;
    ShellMissingReferences& operator=(const ShellMissingReferences&) = delete;

    // 저장 실패 failure가 물어서 풀 수 있는 거부인지다. 대상이 없는 다른 실패(프리팹의 base 등)는
    // 진단 코드가 같아도 거짓이다.
    bool IsRefusal(const AssetDiagnostic& failure) const noexcept;

    // from이 붙은 창 위에서 refused(저장이 거부된 에셋)를 묻는다. 먼저 저장해야 하는 에셋의 끊긴
    // 참조도 함께 보인다. `Remove and Save`면 save, 취소하거나 닫으면 cancel을 한 번 부른다. 오류:
    // 이미 묻는 중 AlreadyExists(Info 로그), 보일 참조가 없음 NotFound, 할당 실패, 창 열기의 오류.
    // 실패하면 아무 콜백도 부르지 않는다.
    Result<void> Ask(const ui::Element& from, Span<const AssetId> refused, SaveCallback&& save,
                     CancelCallback&& cancel) noexcept;

    // 열린 물음을 취소로 닫는다(창 집합이 부서지기 전에 부른다).
    void CloseQuestion() noexcept;

    bool IsPrompting() const noexcept;

    // 열린 물음과 그 목록이다(시험·self-test — 열려 있지 않으면 null).
    ui::CustomDialog* Dialog() const noexcept;
    Span<const MissingReferenceAsset> Assets() const noexcept {
        return assets_.View();
    }

    // 열린 물음이 보이는 id의 줄들이다. 없으면 null이다.
    const MissingReferenceAsset* FindAsset(AssetId id) const noexcept;

private:
    // refused와 그보다 먼저 저장할 에셋의 남은 참조를 assets_에, 다시 저장할 것을 chosen_에, 버릴
    // 대상을 drops_에 모은다.
    Result<void> Collect(Span<const AssetId> refused) noexcept;
    // id의 남은 참조를 assets_에 더한다(이미 있거나 없으면 그대로). hasRequired에 비운 채로 저장할
    // 수 없는 칸이 있는지를 둔다.
    Result<void> AddAsset(AssetId id, bool& hasRequired) noexcept;
    Result<void> AddDrops(AssetId id) noexcept;
    Text TypeNameOf(TypeId type) const noexcept;

    Result<SharedPtr<ui::Element>> BuildContent() const noexcept;
    Result<void> AddLabelRow(ui::VerticalStack& column, const Text& text,
                             float before) const noexcept;
    Result<void> AddReferenceRow(ui::VerticalStack& column,
                                 const MissingReferenceRow& row) const noexcept;
    void HandleClosed(int32 result) noexcept;
    void Clear() noexcept;

    Allocator& allocator_;
    ShellAssetEditing& editing_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::CustomDialog> prompt_;
    Array<MissingReferenceAsset> assets_;
    Array<AssetId> chosen_;
    Array<EditorApprovedDrop> drops_;
    bool isComplete_ = true;
    SaveCallback save_;
    CancelCallback cancel_;
};

} // namespace rocks::editor
