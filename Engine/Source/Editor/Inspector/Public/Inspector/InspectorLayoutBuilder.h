#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorFieldOptions.h>
#include <Inspector/InspectorFieldToggle.h>
#include <Inspector/InspectorSliderRange.h>
#include <Inspector/InspectorTargets.h>
#include <Localization/Loc.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <UiFramework/Application/Platform.h>

// 클래스 배치 함수가 받는 작성기다(Docs/Design/RocksStrata 29장 STD112·ST6d 세부 2 — UE
// IDetailLayoutBuilder). 등록부는 InspectorClassLayout.h다.
namespace rocks::ui {

class Element;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 범주 정렬 우선순위다(UE ECategoryPriority와 같은 순서 — 앞이 먼저 보인다). 지정하지 않은 범주는
// Default다.
enum class InspectorCategoryPriority : uint8 {
    Variable,
    Transform,
    Important,
    TypeSpecific,
    Default,
    Uncommon
};

// 짓기 한 번에 배치 함수들이 남길 수 있는 기록 수 상한이다(넘으면 CapacityExceeded).
inline constexpr usize InspectorMaxLayoutEdits = 256;

// 짓기 한 번의 객체 구획 수·구획 하나의 행 수 상한이다(넘으면 CapacityExceeded — 29장 ST6d 세부
// 3).
inline constexpr usize InspectorMaxObjectSections = 8;
inline constexpr usize InspectorMaxSectionRows = 16;

// 짓기 한 번의 객체 필드 묶음 수 상한이다(클래스 하나의 선언 subobject 수 상한과 같다 — 넘으면
// CapacityExceeded, 47장 CT2).
inline constexpr usize InspectorMaxObjectFields = MaxClassSubobjects;

// 짓기 한 번의 사용자 정의 행 수(묶음 자식 포함)·묶음 수 상한이다(29장 ST6d 세부 6 ST6d4 — 넘으면
// CapacityExceeded). 표본이 256개인 애니메이션 블렌드(표본마다 묶음 하나와 여덟 행)가 모두
// 들어간다.
inline constexpr usize InspectorMaxCustomRows = 2560;
inline constexpr usize InspectorMaxCustomGroups = 320;

// 짓기 한 번에 작성기 하나가 EditField로 꾸밀 수 있는 필드 수 상한이다(29장 ST6d25 — 넘으면
// CapacityExceeded).
inline constexpr usize InspectorMaxFieldEdits = 1024;

// 사용자 정의 행 하나의 메뉴 항목 수 상한이다(29장 ST6d6 — 넘으면 CapacityExceeded).
inline constexpr usize InspectorMaxRowMenuItems = 16;

// 보기 하나의 인스턴스 배치 수 상한이다(29장 ST6d4 — InspectorViewArgs::instanceLayouts).
inline constexpr usize InspectorMaxInstanceLayouts = 16;

// 사용자 정의 행 칸 공장이다(UE FDetailWidgetRow NameContent·ValueContent·WholeRowContent). 격자가
// 행을 묶을 때마다 부른다(가상화로 여러 번 — 지금 상태로 새 요소를 만든다). 빈 SharedPtr은 오류가
// 아니면 InvalidArgument로 다룬다(값 칸·한 행 전체). allocator는 격자 allocator다.
using InspectorRowFactory = Delegate<Result<SharedPtr<ui::Element>>(Allocator&)>;

// 사용자 정의 행의 문맥 메뉴 항목이다(29장 ST6d6 — UE
// FDetailWidgetRow::AddCustomContextMenuAction). 행 메뉴 Edit 묶음 끝에 준 순서로 더한다.
// label·execute는 필수다. enabled(비면 참)는 메뉴를 열 때 한 번, 항목을 누를 때 다시 한 번 묻는다 —
// 그 사이 거짓이 되면 실행하지 않고 Warning이다. 행이 꺼지면 항목도 꺼진다. toolTip은 비면 없다.
struct InspectorRowMenuItem {
    Text label{};
    Delegate<void()> execute{};
    Delegate<bool()> enabled{};
    Text toolTip{};
};

// 사용자 정의 행이다(29장 ST6d4 — UE IDetailCategoryBuilder::AddCustomRow). tag는 범주(묶음 자식은
// 그 묶음) 안에서 유일한 행 이름(UE RowTag — persistId "{기준 타입}/{범주}/{tag}", '/' 없음, 같은
// 범주 필드 도구 이름과 겹치면 짓기가 Warning)이다. name은 표시·검색·접근성 이름(필수 — 한 행
// 전체 행도), filterText는 검색 글자다(둘 다 Loc — 번역되는 표시 문구, 검색은 filterText 원문).
// toolTip은 이름 칸 툴팁이다(비면 없음 — 격자가 이름 칸 요소의 툴팁을 서술로 다시 달므로 makeName이
// 만든 요소에 직접 단 툴팁은 남지 않는다. 필드 경로 행은 비면 필드 도움말이다).
// makeWholeRow가 있으면 이름·값 칸 대신 한 행 전체다. 없으면 makeValue가 필수이고 makeName이 비면
// 기본 이름 칸 (name)이다. visible·enabled(비면 참)는 짓기와 다시 읽기(revision 통지)마다 묻는다 —
// 보임이 바뀌면 다시 짓고 활성만 바뀌면 행 상태만 고친다. copy·paste(비면 메뉴 없음)·canPaste(비면
// paste가 있으면 참)는 행 메뉴·Shift 누름 복사·붙여넣기이고 canCopy(비면 copy가 있으면 참 — UE
// CopyAction의 CanExecute)가 복사 켜짐이다. reset이 있으면 행에 되돌리기 화살표가 생기고
// resetVisible(비면 참)이 보임이다(UE OverrideResetToDefault — 29장 ST6d5). 누르면 reset을
// 부른다(쓰기와 Transaction 제목은 배치 주인 몫). 행이 꺼지면 화살표도 꺼진다. menuItems는 행
// 메뉴에 더할 항목이다(성공하면 기록이 원소를 옮긴다 — 29장 ST6d6). 사용자 정의 행에는
// 편집 조건이 없다(아래 필드 경로 행은 필드의 조건을 따른다). 값은 Inspector가 모른다 — 요소 안 값
// 갱신은 배치 주인이 자기 문서 구독으로 한다. delegate는 보기가 놓일 때까지 불릴 수 있다(잡은
// 상태의 수명은 배치 주인 몫 — 인스턴스 배치).
//
// 사용 예(섹션 행 — 이름 칸은 기본, 값 칸은 콤보):
//   InspectorCustomRow row;
//   row.tag = "Section0";
//   row.name = Loc("MeshEditor.Details.Section", "Section 0");
//   row.filterText = Loc("MeshEditor.Details.SectionFilter", "Section");
//   row.makeValue = InspectorRowFactory::CreateRaw(this, &MeshDetailsLayout::MakeSectionValue0);
//   if (auto added = layout.AddCustomRow("LOD0", Move(row)); !added) { return added; }
//
// field가 비지 않으면 필드 경로 행이다(29장 ST6d7 — UE IDetailGroup::AddPropertyRow). 기준 타입의
// 경로 글(ParsePropertyPath 문법)이 가리키는 필드의 보통 행을 이 자리에 짓는다: 값 칸·되돌리기·
// 복사·편집 조건·자식 행·Transaction 제목이 필드 행과 같다. name이 비면 필드 표시 이름이고,
// filterText가 비면 이름을 바꾼 행도 필드 표시 이름으로 찾는다. enabled가 거짓이면 행과 자식이
// 꺼지고 쓰기를 거절한다. makeValue를 주면 값 칸만 그 요소로 바뀌고 나머지는 필드 행 그대로다(UE
// IDetailPropertyRow::CustomWidget의 ValueContent). 그 칸의 쓰기와 다시 보이기는 배치 주인 몫이다.
// makeAfterValue는 그 값 칸 뒤에 붙는 요소다(뜻은 InspectorFieldEdit의 것과 같고, 필드 경로 행만
// 받는다). 이름과 행 전체의 공장·복사·붙여넣기·되돌리기·메뉴 항목은 함께 줄 수 없다. 경로는 필드와
// 배열 번호만 지난다(Set·Map 키, Optional 안은 안 된다). 없는 필드·번호나 노출되지 않은 필드면
// 행이 없고 Warning이다. InstancedStruct 필드는 지금 담긴 struct의 멤버로 풀고, 비었거나 대상마다
// 형이 다르면 조용히 행이 없다(29장 ST6d9). 지나는 배열의 원소 수나 담긴 형이 바뀌면 다시 짓는다.
// objects를 주면 보기 대상 대신 그 객체들의 필드다(같은 문서의 객체 — 경로는 objects의 공통
// 타입에서 푼다, 읽기·쓰기·되돌리기도 objects다). 문서에 없는 객체는 빼고, 남은 것이 없으면 행이
// 없다. 둘 다 Warning이다.
//
// slider는 숫자 칸의 끌기 범위다(필드 메타의 것보다 앞선다 — 값이 어디서 왔는지에 따라 범위가 다른
// 필드). childNames는 자식 행의 이름이다(보이는 차례 — 비었거나 모자란 자리는 멤버 이름 그대로,
// 성공하면 기록이 원소를 옮긴다). 둘 다 필드 경로 행만 받는다.
//
// onDoubleClicked는 그 행이나 그 아래 행을 두 번 누를 때 부른다(값 칸이 처리한 누름은 빼고).
//
// afterFields가 참이면 범주의 필드 행 뒤에 온다(묶음의 자식에는 줄 수 없다). subdued는 이름을
// 흐리게 그리고, nameNote는 이름 아래에 흐린 글을 보인다. 둘 다 기본 이름 칸에만 걸린다(29장
// ST6d13). nameWarning은 이름과 값 아래에 행 전체 폭으로 경고 아이콘과 함께 보이는 글이고, 길면
// 줄을 바꾼다(29장 ST6d30). nameWarningIsError면 오류 색이다.
//
// acceptsAsset은 에셋 칸이 받는 에셋을 더 좁힌다. 형식이 맞는 에셋마다 묻는다. 필드 경로 행만
// 받는다.
//
// hidesToggle은 이름 앞의 조건 체크를 보이지 않는다. 조건이 거짓이면 행이 꺼진다. 값을 보이기만
// 하는 화면에 쓴다. 필드 경로 행만 받는다.
//
// hidesValueActions는 기본값 되돌리기, 복사, 붙여넣기를 행에서 뺀다(UE가 handle 없이 만드는 사용자
// 정의 행 — Mobility). 필드 경로 행만 받는다.
//
// fieldGroup은 행이 들어갈 범주 안 하위 묶음의 경로다("Build", 더 깊으면 "Build|Tools"). 필드의
// 하위 범주와 같은 묶음이고, 행은 그 묶음의 맨 앞에 온다. 그 묶음에 필드가 없으면 새로 만든다.
// 필드 경로 행, 묶음의 자식, afterFields인 행에는 줄 수 없다. categoryName은 필드 없이 이런 행만
// 있는 범주의 표시 이름이다. 범주의 우선순위를 정하는 EditCategory와 달리 순서에 영향을 주지 않고,
// EditCategory가 이름을 주면 그것이 먼저다. 묶음의 자식에는 줄 수 없다.
//
// 사용 예(LOD 1의 화면 크기 행):
//   InspectorCustomRow row;
//   row.tag = "ScreenSize";
//   row.field = "sourceLods[1].screenSize";
//   if (auto added = layout.AddCustomRow("LOD1", Move(row)); !added) { return added; }
//
// 사용 예(다른 객체의 값 하나):
//   const ObjectHandle node[] = {parameterNode};
//   row.field = "properties.defaultValue";
//   row.objects = node;   // 기록이 복사한다
struct InspectorCustomRow {
    StringView tag{};
    StringView field{};
    Span<const ObjectHandle> objects{};
    Text name{};
    Text filterText{};
    Text toolTip{};
    bool advanced = false;
    Optional<ui::PropertyGridValueWidth> valueWidth{};
    InspectorRowFactory makeName{};
    InspectorRowFactory makeValue{};
    InspectorRowFactory makeAfterValue{};
    InspectorRowFactory makeWholeRow{};
    Delegate<bool()> visible{};
    Delegate<bool()> enabled{};
    // 행의 요소나 메뉴 항목이 대상을 고치는지다(대상에 무엇을 하는 단추 등). 참이면 고칠 수 없는
    // 문서(읽기 전용 레벨 등)에서 행이 꺼진다. enabled는 그 밖의 조건만 답한다.
    bool editsTargets = false;
    Delegate<void()> copy{};
    Delegate<void()> paste{};
    Delegate<bool()> canPaste{};
    Delegate<bool()> canCopy{};
    Delegate<void()> reset{};
    Delegate<bool()> resetVisible{};
    Delegate<void()> onDoubleClicked{};
    Span<InspectorRowMenuItem> menuItems{};
    Optional<InspectorSliderRange> slider{};
    Span<Text> childNames{};
    bool afterFields = false;
    bool subdued = false;
    Text nameNote{};
    Text nameWarning{};
    bool nameWarningIsError = false;
    Delegate<bool(AssetId)> acceptsAsset{};
    bool hidesToggle = false;
    bool hidesValueActions = false;
    StringView fieldGroup{};
    Text categoryName{};
};

// 필드의 보통 행을 제자리에서 꾸미는 것들이다(29장 ST6d25 — UE IDetailPropertyRow). 뜻은
// InspectorCustomRow의 같은 이름과 같다. 비운 것은 필드의 것 그대로다. 이름을 바꾼 행은 필드 표시
// 이름으로도 찾는다. enabled가 거짓이면 행과 자식이 꺼지고 쓰기를 거절한다. hidden이면 행과 자식을
// 만들지 않고 나머지는 쓰지 않는다. HideField와 달리 struct 안의 필드도 숨긴다. 같은 필드의 경로
// 행은 그대로 보인다. makeAfterValue는 값 칸 뒤에 붙는 요소다(29장 ST6d27 — 그 값과 이어진 화면을
// 여는 작은 단추 등). 값 칸은 남은 폭을 채운다. 행이 꺼지거나 읽기 전용이면 이것도 꺼진다. 값 칸이
// 없는 행(배열 머리 등)에는 붙지 않는다. delegate는 보기가 놓일 때까지 불릴 수 있다.
//
// 사용 예(없는 이름의 경고):
//   InspectorFieldEdit edit;
//   edit.nameWarning = Loc("Lamp.Details.NoSocket", "The mesh has no socket with this name.");
//   if (auto edited = layout.EditField("properties.socket", Move(edit)); !edited) { return edited;
//   }
struct InspectorFieldEdit {
    Text name{};
    Text toolTip{};
    Text nameNote{};
    Text nameWarning{};
    bool nameWarningIsError = false;
    bool subdued = false;
    bool hidden = false;
    Optional<InspectorSliderRange> slider{};
    Delegate<bool()> enabled{};
    Delegate<bool(AssetId)> acceptsAsset{};
    InspectorRowFactory makeAfterValue{};
};

// 사용자 정의 행 공장이 보기와 같은 모양으로 위젯을 만들 재료다(29장 ST6d5 — UE
// IDetailLayoutBuilder::GetDetailFont·GetThumbnailPool). 짓기 동안 원본이 채운다. shaper는
// SharedPtr 사본이라 행 위젯이 보기보다 오래 살아도 안전하다. 보기가 다시 지어지면 행 공장이 다시
// 불리므로 배치 함수는 짓기마다 RowUi()를 다시 읽는다(지난 짓기의 값을 쥐지 않는다). assets는 에셋
// 칸 (InspectorObjectEntryBox)이 쓰는 에셋 문맥이다.
struct InspectorRowUi {
    SharedPtr<ui::TextShaper> shaper{};
    ui::Platform platform{};
    float fontSize = 0;
    InspectorAssetContext assets{};
};

// 사용자 정의 묶음이다(29장 ST6d4 — UE IDetailCategoryBuilder::AddGroup). 머리 행은
// 격자 Group 항목이라 이름 칸만 있고(값 칸 없음 — UiToolkit 35장), makeWholeRow가 있으면 머리가 한
// 행 전체다. name은 필수다. rows는 자식 행이다(성공하면 기록이 원소의 delegate·Text를 옮긴다 —
// tag는 남는다). parent가 비지 않으면 같은 범주에 먼저 더한 그 tag의 묶음 안에 든다(UE
// IDetailGroup::AddGroup — 그 묶음의 행 뒤, 더한 차례). 묶음의 tag는 범주 안에서 유일하다. 처음에는
// 펼쳐 있고 initiallyCollapsed면 접힌다(펼침 기억이 있으면 그것). copy·canCopy·paste·canPaste는
// 머리 행 메뉴·Shift 누름 복사·붙여넣기다(뜻은 InspectorCustomRow와 같다 — 29장 ST6d6, UE 사용자
// 정의 빌더 머리 행 CopyAction·PasteAction). menuItems는 머리 행 메뉴에 더할 항목이다(행의 것과
// 같다). afterFields가 참이면 범주의 필드 행 뒤에 온다(맨 위 묶음만 — 29장 ST6d13).
// expandOnBuild가 참이면 이번에 지은 뒤 사용자가 펼친 것처럼 펼친다(접힘 기억보다 앞선다). 배치가
// 접힌 묶음에 행을 더한 다음 한 번만 준다(29장 ST6d19). currentName이 있으면 값을 다시 읽을
// 때마다 물어 name 대신 쓴다(29장 ST6d20). 값에서 온 이름이 바뀌어도 다시 짓지 않는다. 이름 칸은
// makeWholeRow를 준 배치가 스스로 고치고, 이 이름은 검색과 접근성에 쓰인다.
//
// 사용 예(Surface 묶음 안의 Detail 묶음):
//   InspectorCustomGroup inner;
//   inner.tag = "Surface.Detail";
//   inner.parent = "Surface";
//   inner.name = Loc("Lamp.Details.Detail", "Detail");
//   inner.rows = rows;
//   if (auto added = layout.AddCustomGroup("Lamp", Move(inner)); !added) { return added; }
struct InspectorCustomGroup {
    StringView tag{};
    StringView parent{};
    Text name{};
    Text filterText{};
    bool advanced = false;
    bool initiallyCollapsed = false;
    InspectorRowFactory makeWholeRow{};
    Delegate<void()> copy{};
    Delegate<bool()> canCopy{};
    Delegate<void()> paste{};
    Delegate<bool()> canPaste{};
    Span<InspectorRowMenuItem> menuItems{};
    Span<InspectorCustomRow> rows{};
    bool afterFields = false;
    bool expandOnBuild = false;
    Delegate<Text()> currentName{};
};

// 보기 원본이 쥐는 다시 짓기 신호다(공개 API 아님 — InspectorRefreshRequest가 약하게 가리킨다,
// 원본이 놓이면 함께 사라진다).
struct InspectorRefreshSignal {
    Delegate<void()> request{};
};

// 보기 다시 짓기 요청이다(29장 ST6d4 — UE IDetailLayoutBuilder::ForceRefreshDetails). 배치 주인이
// 값으로 쥔다. Request는 다음 프레임에 같은 대상으로 다시 짓는다(화면 트리 밖이면 바로). 보기가
// 없어졌거나 빈 요청이면 아무 일도 없다. 행 안 콜백에서 불러도 된다(짓기를 미룬다). 소유 스레드
// 전용이다.
//
// 사용 예:
//   refresh_ = layout.RefreshRequest();   // 배치 함수 안
//   ...
//   refresh_.Request();                   // LOD 수가 바뀐 뒤
class ROCKS_INSPECTOR_API InspectorRefreshRequest {
public:
    InspectorRefreshRequest() noexcept = default;
    explicit InspectorRefreshRequest(WeakPtr<InspectorRefreshSignal> signal) noexcept
        : signal_(Move(signal)) {
    }

    void Request() const noexcept;

    // 요청이 닿을 보기가 아직 있는지다.
    bool IsLive() const noexcept;

private:
    WeakPtr<InspectorRefreshSignal> signal_;
};

// 객체 구획 행 하나다: 구획 필드(struct)의 멤버 도구 이름과 행 이름(UE FComponentTransformDetails의
// "Location" 같은 이름 — Transaction 제목 "Set {이름}"·"Reset {이름}"에도 쓴다). name은 코드
// 문구다(Loc — 필수, 기본값이 없다). keepsRatio는 비율 행이다(29장 ST6d2c2 — x·y·z 숫자 멤버
// struct면 값 칸이 배율 칸이고 이름 뒤에 잠금 버튼, InspectorUserSettings::preserveScaleRatio가
// 켜져 있으면 한 축 쓰기가 대상마다 다른 축을 비율로 맞춘다 — UE FComponentTransformDetails Scale
// 행).
struct InspectorSectionRow {
    StringView member{};
    TextLiteral name;
    bool keepsRatio = false;
};

// 객체 구획이다(29장 ST6d 세부 3 — UE IDetailLayoutBuilder 범주에 다른 객체의 사용자 정의 행을
// 넣기): objects(같은 문서의 객체 — 대상과 달라도 된다)의 field(struct 필드 도구 이름)에서 rows
// 멤버를 그 순서·이름으로 category(맨 위 범주 이름) 맨 위 행으로 넣는다. 행의 읽기·쓰기·명령·
// 기본값은 objects를 대상으로 한다.
struct InspectorObjectSection {
    StringView category{};
    Span<const ObjectHandle> objects{};
    StringView field{};
    Span<const InspectorSectionRow> rows{};
};

// 다른 객체의 필드 전부를 이 보기에 넣는 묶음이다(Docs/Design/RocksStrata 47.5절 CT2 — UE가 읽기
// 전용 EditInline 컴포넌트 필드 안으로 들어가 그 속성을 각자의 범주에 넣는 것). field는 objects를
// 담은 기준 타입 필드의 도구 이름이다(대상마다 그 필드의 객체 하나). objects의 필드는 자기 범주에
// 놓이고 같은 이름의 범주는 하나로 합쳐진다. 읽기·쓰기·기본값은 objects를 대상으로 한다.
struct InspectorObjectFields {
    StringView field{};
    Span<const ObjectHandle> objects{};
};

// 배치 함수가 받는 작성기다(짓기 동안만 산다 — 함수 밖에 두지 않는다). 기준 타입·대상을 읽고 범주
// 우선순위·숨김·표시 이름을 기록한다. 같은 범주에 우선순위를 여러 번 주면 마지막 것이고, 표시
// 이름은 비지 않은 이름을 준 마지막 기록이다(파생 배치가 부모 뒤에 불리므로 파생이 이긴다). 실패한
// 배치 함수의 기록은 모두 버린다. 소유 스레드 전용이다.
//
// 사용 예(배치 함수):
//   Result<void> LayoutLamp(InspectorLayoutBuilder& layout) noexcept {
//       if (auto edited = layout.EditCategory("Light", InspectorCategoryPriority::Important);
//           !edited) {
//           return edited;
//       }
//
//       return layout.HideField("debugColor");
//   }
class ROCKS_INSPECTOR_API InspectorLayoutBuilder {
public:
    InspectorLayoutBuilder(Allocator& allocator, const TypeLease& base,
                           Span<const ObjectHandle> targets, ObjectRegistry& registry,
                           const ObjectAccessContext& access, StringView instance = {}) noexcept;

    InspectorLayoutBuilder(const InspectorLayoutBuilder&) = delete;
    InspectorLayoutBuilder& operator=(const InspectorLayoutBuilder&) = delete;

    // 맨 위 범주 name(범주 경로의 첫 이름 — "Behavior|Limits"면 "Behavior")의 우선순위를 정한다
    // (UE IDetailLayoutBuilder::EditCategory). displayName이 비지 않으면 그 범주 행 이름이다(UE
    // NewLocalizedDisplayName — 리플렉션 필드가 없는 레이아웃 범주는 CategoryText가 수집되지
    // 않으므로 Loc을 준다, Docs/Design/Localization 6.2절 LZ5a3d). 비우면 범주 메타데이터 Text다.
    // name은 식별자(범주 경로)다. 그 범주에 필드·구획 행이 없고 사용자 정의 행·묶음도 없으면
    // 아무 일도 없다(사용자 정의 행만 있는 새 범주는 이 이름을 쓰고, 비었으면 name 그대로 보이며
    // Warning — 29장 ST6d4). 오류: 빈 이름 InvalidArgument, 기록 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예:
    //   layout.EditCategory("Transform", InspectorCategoryPriority::Transform,
    //                       Loc("Inspector.Category.Transform", "Transform"));
    Result<void> EditCategory(StringView name, InspectorCategoryPriority priority,
                              Text displayName = Text()) noexcept;
    // 맨 위 범주 category의 머리 내용을 정한다(29장 ST6d6 — UE
    // IDetailCategoryBuilder::HeaderContent). 범주 행이 이름과 폭을 반씩 나눠 놓는다. 여러 번이면
    // 마지막 기록이 이긴다. make는 격자가 범주 행을 묶을 때마다 불리고 보기가 놓일 때까지 산다(빈
    // SharedPtr을 돌려주면 내용 없음). 그 범주에 보일 행이 없으면 아무 일도 없다. 오류: 빈 이름·빈
    // 공장 InvalidArgument, 기록 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예:
    //   layout.SetCategoryHeader("LOD1", InspectorRowFactory::CreateRaw(this, &Layout::MakeNote));
    Result<void> SetCategoryHeader(StringView category, InspectorRowFactory make) noexcept;
    // 맨 위 범주 category의 고급 행 펼침을 정한다(29장 ST6d7 — UE
    // IDetailCategoryBuilder::SetShowAdvanced). 다시 지을 때마다 저장된 펼침 대신 이 값이 되고,
    // 사용자가 누른 펼침은 다음 다시 짓기까지 남는다. 여러 번이면 마지막 기록이 이긴다. 고급 행이
    // 없으면 아무 일도 없다. 오류는 EditCategory와 같다.
    //
    // 사용 예:
    //   layout.SetShowAdvanced("LOD0", false);
    Result<void> SetShowAdvanced(StringView category, bool expanded) noexcept;
    // 맨 위 범주 category를 처음에 접는다(29장 ST6d13 — UE
    // IDetailCategoryBuilder::InitiallyCollapsed). 펼침 기억이 있으면 그것이고, 다시 지어도
    // 사용자가 누른 펼침이 남는다. 오류는 EditCategory와 같다.
    //
    // 사용 예:
    //   layout.SetInitiallyCollapsed("Post Process Overrides");
    Result<void> SetInitiallyCollapsed(StringView category) noexcept;
    // 맨 위 범주 name을 숨긴다(그 아래 묶음·필드 모두). 오류는 EditCategory와 같다.
    Result<void> HideCategory(StringView name) noexcept;
    // 기준 타입의 최상위 필드 하나(도구 이름 — FlattenStruct 필드면 올린 멤버 모두)를 숨긴다. 없는
    // 필드면 아무 일도 없다. 오류는 EditCategory와 같다.
    Result<void> HideField(StringView toolName) noexcept;
    // 기준 타입의 최상위 필드 하나와 그 아래 행(원소·Map 값·struct 멤버)의 ClassReference 후보를
    // base나 그 파생으로 더 좁힌다(UE IPropertyHandle::SetInstanceMetaData("MetaClass") — 필드 형을
    // 적은 모듈이 그 클래스를 모를 때). 필드 메타 거름·행 기대 형식에 더해지는 조건이고 지금 값
    // 표시·쓰기 검사는 바꾸지 않는다. 같은 필드에 여러 번이면 마지막 기록(파생 배치)이 이긴다. 없는
    // 필드면 아무 일도 없다(이름은 배치가 확인한다). 오류: 빈 이름·빈 base InvalidArgument, 기록
    // 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예(WorldSettings의 ClassRef<Actor> 필드를 GameDirector로):
    //   layout.RestrictFieldClass("directorOverride", GeneratedType<GameDirector>::Id());
    Result<void> RestrictFieldClass(StringView toolName, TypeId base) noexcept;
    // 기준 타입의 최상위 필드 하나와 그 아래 행의 ClassReference 후보 가운데 accepts가 참을 돌려준
    // 클래스만 남긴다(기반 하나로 적을 수 없는 조건 — UE OnlyPlaceable). RestrictFieldClass와 함께
    // 쓰면 둘 다 통과해야 한다. accepts는 후보를 물을 때마다 불리므로 잡은 상태는 보기가 놓이거나
    // 다시 지어질 때까지 살아야 한다. 그 밖의 규칙과 오류는 RestrictFieldClass와 같고, 빈 accepts는
    // InvalidArgument다.
    //
    // 사용 예(놓을 수 있는 Actor만):
    //   layout.FilterFieldClasses("childActorClass",
    //       Delegate<bool(const TypeLease&)>::CreateLambda([](const TypeLease& type) noexcept {
    //           return IsPlaceableActorType(type);
    //       }));
    Result<void> FilterFieldClasses(StringView toolName,
                                    Delegate<bool(const TypeLease&)>&& accepts) noexcept;
    // 기준 타입의 최상위 필드 하나와 그 아래 행의 에셋 참조(AssetId·SoftObjectRef·에셋 문서의 객체
    // 참조)가 받는 에셋을 base나 그 파생(interface면 구현도)으로 더 좁힌다(필드 형을 적은 모듈이 그
    // 에셋 형을 몰라 SoftObjectRef<Object>로 둔 칸). 고르는 창의 후보, Use Selected, 끌어 놓기,
    // 붙여 넣기에 걸리고 지금 값의 표시는 바꾸지 않는다. 그 밖의 규칙과 오류는 RestrictFieldClass와
    // 같다.
    //
    // 사용 예(물체가 그려 넣을 가상 텍스처 목록):
    //   layout.RestrictFieldAsset("virtualTextures", GeneratedType<RuntimeVirtualTexture>::Id());
    Result<void> RestrictFieldAsset(StringView toolName, TypeId base) noexcept;
    // 기준 타입의 최상위 필드 하나의 행에 배치가 여닫는 체크 상자를 둔다(29장 ST6d14 — 규칙은
    // InspectorFieldToggle). 필드 자신의 인라인 토글 상자를 대신한다. 상자와 되돌리기는 타입의
    // CanEdit가 거부한 행에서도 눌린다(그 잠금을 여닫는 상자다). 같은 필드에 여러 번이면 마지막
    // 기록이 이기고, 행이 없는 필드면 아무 일도 없다. 오류: 빈 이름·빈 state·change
    // InvalidArgument, 기록 상한 CapacityExceeded, 할당 실패.
    Result<void> SetFieldToggle(StringView toolName, InspectorFieldToggle&& toggle) noexcept;
    // 기준 타입의 최상위 필드 하나의 툴팁 끝에 note 한 줄을 더한다(29장 ST6d14 — 값이 왜 잠겼는지
    // 등). 설정 화면 hook(InspectorEditGate)의 안내가 있으면 그것을 보인다. 여러 번이면 마지막
    // 기록이 이기고, 행이 없는 필드면 아무 일도 없다. 오류: 빈 이름·빈 note InvalidArgument, 기록
    // 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예:
    //   layout.SetFieldNote("maxLodLevel", Loc("Lamp.Inherited", "Inherited from the parent."));
    Result<void> SetFieldNote(StringView toolName, Text note) noexcept;
    // String·Name·Guid 필드 하나의 행을 배치가 주는 후보의 콤보로 바꾼다(29장 ST6d15·ST6d16 —
    // 규칙은 InspectorFieldOptions). path는 기준 타입에서 그 필드까지의 도구 이름을 점으로 이은
    // 글이다. struct 멤버까지 가고, 배열 원소와 InstancedStruct 안의 필드는 맞지 않는다. 필드
    // 자신의 후보 함수보다 먼저고 필드 공장(InspectorValueEditors::RegisterField)보다는 뒤다. 여러
    // 번이면 마지막 기록이 이기고, 맞는 행이 없으면 아무 일도 없다. 오류: 빈 path·빈 list
    // InvalidArgument, 기록 상한 CapacityExceeded, 할당 실패.
    //
    // 사용 예:
    //   layout.SetFieldOptions("start.socketName", Move(options));
    Result<void> SetFieldOptions(StringView path, InspectorFieldOptions&& options) noexcept;
    // 객체 구획을 기록한다(복사한다 — 객체 거르기·필드 확인은 짓는 쪽이 하고 맞지 않으면 그
    // 구획·행을 짓지 않고 Warning이다). 오류: 빈 category·field·objects·rows·멤버 이름
    // InvalidArgument, objects가 InspectorMaxTargets 넘음·구획 수·행 수 상한 CapacityExceeded,
    // 할당 실패.
    Result<void> AddObjectSection(const InspectorObjectSection& section) noexcept;
    // 다른 객체의 필드 전부를 넣는다(복사한다 — 객체 거르기는 짓는 쪽이 하고 남은 객체가 없으면
    // Warning 뒤 뺀다). 범주 순서와 묶음 행 규칙은 47.5.1절이다. 그 객체 타입의 배치 함수가 자기
    // 작성기로 한 번 불리고, 거기서는 Instance()가 field다. 오류: 빈 field·objects
    // InvalidArgument, 기준 타입에 없는 필드 NotFound, 같은 필드를 두 번 AlreadyExists, 안쪽
    // 작성기(Instance()가 비지 않음)에서 부르면 Unsupported, 객체·묶음 수 상한 CapacityExceeded,
    // 할당 실패.
    //
    // 사용 예(Actor의 선언 컴포넌트):
    //   layout.AddObjectFields({.field = "pointLightComponent", .objects = lights.View()});
    Result<void> AddObjectFields(const InspectorObjectFields& fields) noexcept;
    // 이 작성기가 다른 객체의 필드 묶음을 위한 것이면 그 필드 이름이다(보기 대상의 작성기면 빈
    // 글자). 같은 타입의 배치가 "직접 골랐을 때"와 "Actor 속성 안"을 가른다.
    StringView Instance() const noexcept {
        return instance_;
    }

    // 맨 위 범주 순서를 정한다(UE SortCategories — 29장 ST6d4): 나열한 범주를 그 순서로 맨 앞에,
    // 나머지는 지금 규칙(우선순위 → 처음 나온 순서)대로 뒤에 둔다. 없는 이름은 무시한다. 여러
    // 번이면 마지막 기록이 이긴다. 오류: 빈 이름 InvalidArgument, 기록 상한 CapacityExceeded, 할당
    // 실패.
    //
    // 사용 예:
    //   const StringView order[] = {"Material Slots", "LODCustomMode", "LOD0", "Clothing"};
    //   layout.SortCategories(order);
    Result<void> SortCategories(Span<const StringView> names) noexcept;
    // category(맨 위 범주 이름 — '|' 없음)에 사용자 정의 행을 더한다(row의 delegate를 옮긴다). 범주
    // 안 순서는 객체 구획 → 사용자 정의 행·묶음(기록 순서) → 필드 행 → afterFields인 행·묶음(기록
    // 순서)이다. 오류: 빈 category·tag·
    // name(필드 경로 행은 빈 name 허용), category의 '|'·tag의 '/', makeValue와 makeWholeRow가 모두
    // 없음, 필드 경로 행에 칸 공장·동작·메뉴 항목을 함께 줌, 경로 행이 아닌데 objects를 줌, 메뉴
    // 항목의 빈 label·execute, 경로 행이 아닌데 slider·childNames·acceptsAsset·hidesToggle·
    // hidesValueActions를 줌
    // InvalidArgument, 같은 범주 같은 tag AlreadyExists, 행·메뉴 항목·객체 상한 CapacityExceeded,
    // 할당 실패(실패하면 row는 그대로다).
    Result<void> AddCustomRow(StringView category, InspectorCustomRow&& row) noexcept;
    // category에 사용자 정의 묶음을 더한다(group.rows 원소를 옮긴다). 자식 tag는 묶음 안에서
    // 유일하다. 오류: AddCustomRow 규칙(묶음 머리·자식 모두 — 머리는 칸 공장이 없어도 된다), 자식
    // 행이나 묶음 안 묶음의 afterFields InvalidArgument, 같은
    // 범주 같은 tag(맨 위 행과 모든 묶음)·묶음 안 같은 자식 tag AlreadyExists, 없는 parent
    // NotFound, 행·묶음 상한 CapacityExceeded, 할당 실패(실패하면 아무것도 기록하지 않는다 — 옮기기
    // 전에 검사한다).
    Result<void> AddCustomGroup(StringView category, InspectorCustomGroup&& group) noexcept;
    // path(ParsePropertyPath 문법 — 기준 타입의 필드나 배열 원소)의 보통 행을 제자리에서
    // 꾸민다(29장 ST6d25 — UE IDetailLayoutBuilder::EditDefaultProperty). 행의 자리·값
    // 칸·되돌리기·메뉴는 그대로다. 행이 없으면(숨긴 필드, 없는 원소, 빈 InstancedStruct) 아무 일도
    // 없고, 없는 이름이나 Set·Map 키를 지나는 경로는 짓기가 Warning이다. 오류: 빈 path
    // InvalidArgument, 원소로 끝나는 path에 hidden InvalidArgument, 같은 path를 두 번
    // AlreadyExists, 상한 CapacityExceeded, 할당 실패(실패하면 edit는 그대로다).
    //
    // 사용 예:
    //   layout.EditField("properties.clip", Move(edit));
    Result<void> EditField(StringView path, InspectorFieldEdit&& edit) noexcept;
    // 이 보기의 다시 짓기 요청이다(원본이 신호를 주지 않았으면 빈 요청 — Request가 아무것도 하지
    // 않는다).
    InspectorRefreshRequest RefreshRequest() const noexcept {
        return InspectorRefreshRequest(refreshSignal_);
    }

    // 원본이 짓기 전에 부른다(배치 함수가 부르지 않는다).
    void SetRefreshSignal(WeakPtr<InspectorRefreshSignal> signal) noexcept {
        refreshSignal_ = Move(signal);
    }

    // 사용자 정의 행 공장의 UI 재료다(짓기마다 원본이 채운다 — 비었으면 shaper가 null).
    //
    // 사용 예(배치 함수가 행 공장에 넘김):
    //   const InspectorRowUi ui = layout.RowUi();
    //   row.makeValue = InspectorRowFactory::CreateLambda(
    //       [this, ui](Allocator& allocator) noexcept { return MakeSlotValue(allocator, ui); });
    const InspectorRowUi& RowUi() const noexcept {
        return rowUi_;
    }

    // 원본이 짓기 전에 부른다(배치 함수가 부르지 않는다).
    void SetRowUi(const InspectorRowUi& ui) noexcept {
        rowUi_ = ui;
    }

    const TypeLease& BaseType() const noexcept {
        return base_;
    }

    Span<const ObjectHandle> Targets() const noexcept {
        return targets_;
    }

    ObjectRegistry& Registry() const noexcept {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept {
        return access_;
    }

    // 배치 함수의 임시 할당에 쓰는 allocator다(짓기 동안).
    Allocator& GetAllocator() const noexcept {
        return allocator_;
    }

    // 짓는 쪽 읽기다: 범주 우선순위(지정 없으면 Default), 숨긴 범주·필드인지.
    InspectorCategoryPriority PriorityOf(StringView category) const noexcept;
    // 마지막 EditCategory가 준 우선순위다(기록이 없으면 빈 값 — 여러 작성기를 합칠 때 쓴다).
    Optional<InspectorCategoryPriority> FindPriority(StringView category) const noexcept;
    // 비지 않은 표시 이름을 준 마지막 EditCategory의 Text다(없으면 null). 다음 기록·Rollback까지
    // 유효하다.
    const Text* CategoryDisplayNameOf(StringView category) const noexcept;
    bool IsCategoryHidden(StringView category) const noexcept;
    bool IsFieldHidden(StringView toolName) const noexcept;
    // SetShowAdvanced의 마지막 기록이다(없으면 값 없음).
    Optional<bool> ShowAdvancedOf(StringView category) const noexcept;
    // SetInitiallyCollapsed로 기록한 범주인지다.
    bool IsInitiallyCollapsed(StringView category) const noexcept;
    // RestrictFieldClass의 마지막 기록 base다(없으면 빈 TypeId).
    TypeId FieldClassOf(StringView toolName) const noexcept;
    // FilterFieldClasses의 마지막 기록이다(없으면 null). 마디가 함께 쥔다.
    SharedPtr<Delegate<bool(const TypeLease&)>>
    FieldClassFilterOf(StringView toolName) const noexcept;
    // RestrictFieldAsset의 마지막 기록 base다(없으면 빈 TypeId).
    TypeId FieldAssetOf(StringView toolName) const noexcept;
    // SetFieldToggle의 마지막 기록이다(없으면 null). 마디가 함께 쥔다.
    SharedPtr<InspectorFieldToggle> FieldToggleOf(StringView toolName) const noexcept;
    // 도구 이름 tools를 이은 경로의 SetFieldOptions 마지막 기록이다(없으면 null). 마디가 함께 쥔다.
    SharedPtr<InspectorFieldOptions> FieldOptionsOf(Span<const StringView> tools) const noexcept;
    // SetFieldNote의 마지막 기록이다(없으면 null). 다음 기록·Rollback까지 유효하다.
    const Text* FieldNoteOf(StringView toolName) const noexcept;

    // 기록한 구획 행·구획이다(짓는 쪽 읽기 — 기록 순서).
    struct SectionRow {
        String member;
        TextLiteral name;
        bool keepsRatio = false;
    };

    struct Section {
        String category;
        Array<ObjectHandle> objects;
        String field;
        Array<SectionRow> rows;
    };

    Span<const Section> Sections() const noexcept {
        return sections_.View();
    }

    // 기록한 객체 필드 묶음이다(짓는 쪽 읽기 — 기록 순서). field는 기준 타입 필드 번호다.
    struct ObjectFields {
        usize field = 0;
        Array<ObjectHandle> objects;
    };

    Span<const ObjectFields> ObjectFieldSets() const noexcept {
        return objectFields_.View();
    }

    // 기록한 사용자 정의 행·묶음이다(짓는 쪽 읽기 — 기록 순서, 묶음 바로 뒤에 그 자식 행이 parent로
    // 묶음 번호를 가리킨다. 묶음 안 묶음은 바깥 묶음보다 뒤 어디에든 있다). 원본은 짓기 전에
    // TakeCustoms로 자기 저장소로 옮긴다(delegate가 보기 수명만큼 산다 — 배치 함수는 부르지
    // 않는다).
    struct Custom {
        String category;
        String tag;
        // 필드 경로 행의 경로 글이다(아니면 빈 글자 — 기록의 row.field는 비운다).
        String field;
        // 하위 묶음까지의 범주 경로다("Preview|Build" — row.fieldGroup이 비면 빈 글자, 기록의
        // row.fieldGroup은 비운다).
        String groupPath;
        // 묶음 자식이면 묶음 기록 번호다(맨 위면 NoCustomParent).
        uint32 parent = NoCustomParent;
        bool group = false;
        bool initiallyCollapsed = false;
        // 행을 만들지 않고 field의 보통 행을 꾸미는 기록이다(EditField — category·tag는 비어 있다).
        bool inPlace = false;
        // 그 행을 만들지 않는다(inPlace만 — InspectorFieldEdit::hidden).
        bool hidden = false;
        bool expandOnBuild = false;
        Delegate<Text()> currentName{};
        InspectorCustomRow row{};
        // 행 메뉴 항목이다(row.menuItems에서 옮겼다 — 기록의 row.menuItems는 빈 Span).
        Array<InspectorRowMenuItem> menuItems;
        // 필드 경로 행의 제 대상이다(비면 보기 대상 — 기록의 row.objects는 빈 Span).
        Array<ObjectHandle> objects;
        // 필드 경로 행의 자식 행 이름이다(row.childNames에서 옮겼다 — 기록의 row.childNames는 빈
        // Span).
        Array<Text> childNames;
    };

    // 기록한 범주 머리 내용이다(원본이 TakeCategoryHeaders로 자기 저장소로 옮긴다).
    struct CategoryHeader {
        String category;
        InspectorRowFactory make{};
    };

    static constexpr uint32 NoCustomParent = NumericLimits<uint32>::Max();

    // 기록을 out 끝으로 옮기고 비운다(원본이 짓기 전에 — 오류: 할당 실패, 그때 기록은 그대로다).
    Result<void> TakeCustoms(Array<Custom>& out) noexcept;

    // 범주 머리 기록을 out 끝으로 옮긴다(기록 순서 — 같은 범주는 뒤 기록이 이긴다. 오류: 할당 실패,
    // 그때 기록은 그대로다).
    Result<void> TakeCategoryHeaders(Array<CategoryHeader>& out) noexcept;

    Span<const Custom> Customs() const noexcept {
        return customs_.View();
    }

    // SortCategories의 마지막 기록이다(없으면 빈 배열 — 다음 기록·Rollback까지 유효하다).
    Result<void> SortedCategories(Array<StringView>& out) const noexcept;

    // 지금까지의 기록 위치다. Rollback(mark)은 그 뒤 기록을 버린다(배치 함수 하나가 실패하면 그
    // 함수 기록만 버린다 — 범주·숨김·구획 모두).
    struct Marker {
        usize edits = 0;
        usize sections = 0;
        usize customs = 0;
        usize objectFields = 0;
    };

    Marker Mark() const noexcept {
        return Marker{.edits = edits_.Size(),
                      .sections = sections_.Size(),
                      .customs = customs_.Size(),
                      .objectFields = objectFields_.Size()};
    }

    void Rollback(Marker mark) noexcept;

private:
    enum class EditKind : uint8 {
        Category,
        HiddenCategory,
        HiddenField,
        FieldClass,
        FieldClassFilter,
        FieldAsset,
        FieldToggle,
        FieldNote,
        FieldOptions,
        CategoryHeader,
        ShowAdvanced,
        CollapsedCategory,
        // SortCategories 한 번의 시작(이름 없음)과 그 이름들이다.
        SortStart,
        SortedCategory
    };

    struct Edit {
        EditKind kind = EditKind::Category;
        InspectorCategoryPriority priority = InspectorCategoryPriority::Default;
        String name;
        // 범주 표시 이름이다(EditCategory만 — 비면 범주 메타데이터 Text). SetFieldNote에서는
        // 안내다.
        Text displayName{};
        // 좁힐 형이다(RestrictFieldClass와 RestrictFieldAsset만).
        TypeId type{};
        // 클래스 후보의 조건이다(FilterFieldClasses만).
        SharedPtr<Delegate<bool(const TypeLease&)>> classFilter{};
        // 범주 머리 내용 공장이다(SetCategoryHeader만).
        InspectorRowFactory header{};
        // 고급 행 펼침이다(SetShowAdvanced만).
        bool expanded = false;
        // 필드 행의 체크 상자다(SetFieldToggle만).
        SharedPtr<InspectorFieldToggle> toggle{};
        // 필드 행의 후보다(SetFieldOptions만 — name은 필드 경로).
        SharedPtr<InspectorFieldOptions> options{};
    };

    Result<void> Record(EditKind kind, StringView name, InspectorCategoryPriority priority,
                        Text displayName, TypeId type = {}) noexcept;
    // kind와 name이 같은 마지막 기록이다(없으면 null — 파생 배치가 부모 뒤에 불리므로 이긴다).
    const Edit* LastEdit(EditKind kind, StringView name) const noexcept;
    // 행 하나를 검사한다(빈·'/' 든 tag, 빈 name, 칸 공장 없음(needsFactory), 메뉴 항목의 빈 label·
    // execute InvalidArgument, 메뉴 항목 상한 CapacityExceeded). 필드 경로 행은 CheckFieldRow다.
    static Result<void> CheckCustomRow(const InspectorCustomRow& row, bool needsFactory) noexcept;
    // 필드 경로 행이 필드 행의 동작을 다시 정하지 않는지다(칸 공장·동작·메뉴 항목이 있으면
    // InvalidArgument).
    static Result<void> CheckFieldRow(const InspectorCustomRow& row) noexcept;
    // 메뉴 항목 검사다(CheckCustomRow의 규칙).
    static Result<void> CheckMenuItems(Span<const InspectorRowMenuItem> items) noexcept;
    // from을 기록 to로 옮긴다(to.menuItems·childNames는 수만큼 예약해 두었다 — 실패하지 않는다).
    static void MoveRow(InspectorCustomRow&& from, Custom& to) noexcept;
    // 사용자 정의 기록의 범주 이름 검사다(빈 이름·'|' InvalidArgument).
    static Result<void> CheckCustomCategory(StringView category) noexcept;
    // 맨 위 행이나 묶음(안쪽 포함) 기록에 category·tag가 있는지다.
    bool HasCustomTag(StringView category, StringView tag) const noexcept;
    // category의 묶음 tag의 기록 번호다(없으면 NoCustomParent).
    uint32 FindCustomGroup(StringView category, StringView tag) const noexcept;
    // 묶음 parent의 자식에 tag가 있는지다.
    bool HasChildTag(uint32 parent, StringView tag) const noexcept;
    // 기록 종류마다의 수다(제자리 기록은 행에 들지 않는다).
    usize CustomRowCount() const noexcept;
    usize CustomGroupCount() const noexcept;

    Allocator& allocator_;
    const TypeLease& base_;
    Span<const ObjectHandle> targets_;
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
    StringView instance_;
    Array<Edit> edits_;
    Array<Section> sections_;
    Array<ObjectFields> objectFields_;
    Array<Custom> customs_;
    WeakPtr<InspectorRefreshSignal> refreshSignal_;
    InspectorRowUi rowUi_{};
};

} // namespace rocks::editor
