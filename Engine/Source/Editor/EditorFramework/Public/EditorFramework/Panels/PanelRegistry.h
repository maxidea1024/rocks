#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Localization/LocalizedTextDesc.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/Styles/FontStyle.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

// 패널 내용을 만든다(탭을 처음 열 때 — 닫았다 다시 열면 다시 만든다).
using PanelContentFactory = Delegate<Result<SharedPtr<ui::Element>>(Allocator&)>;
// 탭 머리 글자 레이블을 만든다(셸의 글꼴 shaper — 16.3절).
using PanelLabelFactory =
    Delegate<Result<SharedPtr<ui::TextLabel>>(StringView, const ui::FontStyle&)>;

// 패널 하나의 등록 정보다. 문자열은 Register가 복사한다(표시 이름은 셸 문맥으로 풀어 담는다).
struct PanelDesc {
    // 배치 저장과 다시 열기에 쓰는 고정 ID다(표시 문자열과 분리 — 독 영역 규칙).
    StringView id{};
    // 탭 머리·Window 메뉴에 보이는 이름이다(지역화 문구 — Docs/Design/RocksStrata 16.13절, 필수 —
    // 등록하는 모듈의 namespace를 쓴다).
    LocalizedTextDesc displayName{};
    // 등록한 모듈 이름이다(모듈이 내려가면 CloseOwner로 그 패널을 닫는다).
    StringView owner{};
    PanelContentFactory makeContent{};
};

// 셸의 패널 등록부다(Docs/Design/RocksStrata 16.3절 5 — ST5c MenuRegistry 전의 최소판, UE
// FGlobalTabmanager::RegisterNomadTabSpawner 대응). 등록하면 주 독 영역에 spawner로 올라가고 Window
// 메뉴가 등록 목록으로 패널을 연다. 소유 모듈이 내려가면 CloseOwner가 그 패널을 닫는다(독 영역에는
// 등록 해제가 없어 spawner 항목은 남는다 — ST5c에서 등록 해제와 함께 바꾼다). 소유 스레드에서만
// 쓴다.
//
// 사용 예:
//   (void)panels.Register({.id = "Outliner",
//                          .displayName = {"Strata.Outliner", "Panel.Name", "Outliner"},
//                          .owner = "WorldEditor",
//                          .makeContent = PanelContentFactory::CreateLambda(...)});
//   (void)panels.Open("Log");
class ROCKS_EDITORFRAMEWORK_API PanelRegistry {
public:
    // area는 패널을 여는 주 독 영역이다(이 객체보다 오래 산다). context는 표시 이름을 푸는 셸
    // 문맥이다(사본을 쥔다).
    PanelRegistry(Allocator& allocator, ui::DockManager& area, const TextContextSnapshot& context,
                  PanelLabelFactory&& makeLabel) noexcept;

    PanelRegistry(const PanelRegistry&) = delete;
    PanelRegistry& operator=(const PanelRegistry&) = delete;

    // 패널을 등록한다. 오류: 빈 id·빈 표시 이름 namespace·key·내용 함수 없음 InvalidArgument, 같은
    // id AlreadyExists, 할당 실패 OutOfMemory, 독 영역 등록 오류는 그 오류.
    Result<void> Register(PanelDesc&& desc) noexcept;

    // 패널을 연다(이미 열렸으면 앞으로). 모르는 id는 NotFound다.
    Result<void> Open(StringView id) noexcept;

    // 패널을 relativeTo 패널 옆(side)에 열어 붙인다(기본 배치 만들기 — share는 새 패널의 비율).
    // 모르는 id는 NotFound, 그 밖은 독 영역 Dock의 오류다(relativeTo가 열려 있지 않으면 그 오류).
    Result<void> Dock(StringView id, StringView relativeTo, ui::DockSide side,
                      float share = 0.5f) noexcept;

    // 등록한 패널이 주 독 영역에 열려 있는지다(Window 메뉴 체크 표시 — Docs/Design/RocksStrata
    // 20.4절). 모르는 id와 창 밖으로 띄운 패널은 거짓이다(띄우면 등록이 그 창 영역으로 옮겨 간다).
    bool IsOpen(StringView id) const noexcept;

    // owner 모듈이 등록한 열린 패널을 모두 닫는다.
    void CloseOwner(StringView owner) noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    // index번째 등록의 ID와 표시 이름이다(Window 메뉴 — 등록 순서).
    StringView IdAt(usize index) const noexcept;
    StringView DisplayNameAt(usize index) const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : id(allocator), displayName(allocator), owner(allocator) {
        }

        String id;
        String displayName;
        String owner;
        PanelContentFactory makeContent;
    };

    Allocator& allocator_;
    ui::DockManager& area_;
    TextContextSnapshot context_;
    PanelLabelFactory makeLabel_;
    Array<UniquePtr<Entry>> entries_;
};

} // namespace rocks::editor
