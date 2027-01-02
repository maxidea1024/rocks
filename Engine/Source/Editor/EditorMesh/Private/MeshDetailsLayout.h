#pragma once

#include "MeshDialog.h"
#include "MeshEditTarget.h"
#include "MeshEditorWindow.h"
#include "MeshStagedSettings.h"
#include "Preview/MeshPreviewState.h"

#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Inspector/InspectorAssetContext.h>
#include <Inspector/InspectorLayoutBuilder.h>

#include <AssetRuntime/BulkData.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <Mesh/Common/MeshSectionInfo.h>
#include <Mesh/MeshBuildSettings.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks {

class JsonValue;
class JsonWriter;
class SkeletalMesh;
class SkeletalMeshLodSettings;
class StaticMesh;
struct MeshMaterialSlot;
struct MeshSectionInfoEntry;
struct LostClothBinding;
struct MeshSourceData;
struct SectionSlot;
struct SkeletalLodGroupNames;
struct MeshLodGroup;
struct TargetProfile;
template <class S>
class StructRefArray;

} // namespace rocks

namespace rocks::ui {

class Button;
class CheckBox;
class ComboButton;
class EditableTextBox;
class Element;
class MenuAnchor;
class MessageDialog;
class NumericEntryBox;
class StackPanel;
class TextComboBox;
class TextLabel;
class VectorInputBox;
class WrapStack;
enum class AppMessageType : uint8;
enum class AppReturnType : uint8;
enum class CheckState : uint8;

} // namespace rocks::ui

namespace rocks::editor {

class AssetEditorWindow;
class EditCommands;
class EditDocument;
class MeshEditorExtensions;
class MeshLodImport;
enum class MeshLodImportMode : uint8;
class InspectorAssetEntryBox;
class InspectorObjectEntryBox;

// 메시 편집기 창의 Details 상태다(Docs/Design/MeshEditor 8.2절 — UE FPersonaMeshDetails·
// FStaticMeshDetails + FMeshMaterialsLayout). 창이 만들어 쥐고, 세부 공장에 인스턴스 배치
// (AssetDetailsArgs::instanceLayouts — 메시 타입, Customize)로 건다. Material Slots 범주(머리 행·
// 슬롯 행 — 8.3절), 범주 순서(8.4절), LOD Picker 범주(8.7절), 보이는 LOD마다 "LOD n" 범주와 섹션
// 행(8.6절)·LOD 설정 행(8.7절), LOD Settings 범주와 축소 묶음(9장·18장·19장), 정적 메시의 빌드
// 묶음과 Polyte Settings 범주(9장·18장)다.
//
// 값 맞추기: 문서 revision마다 지금 모양을 다시 구한다. 행 구성(슬롯 수·덧씌움 줄 보임·LOD마다
// 머리 글·섹션 수·꺼진 섹션)이 바뀌면 보기 다시 짓기를 요청하고, 그대로면 살아 있는 행 요소의
// 값만 맞춘다(이름 칸은 초점이 있고 편집 중이면 그대로). 원본 LOD의 묶음 슬롯 이름은 원본
// 정체(위상과 묶음 이름 속성의 bulk 내용)로 기억해 이름·머티리얼 바꾸기에 원본을 다시 열지 않는다.
//
// 쓰기: 모두 EditFields 한 번(UE Transaction 제목 — 8.3절 6 표)이다. 같은 값이면 기록이 없다.
// 명령이 Success가 아니면 Warning 로그다. LOD 설정 에셋의 값은 에셋을 바꾼 Transaction이 닫히기
// 전에 메시로 옮겨 함께 기록한다. 창을 열 때 낡아 있던 값만 기록 없이 옮긴다(FollowLodSettings).
//
// 수명: SharedPtr::TryMake로 만든다. Start부터 Release까지 문서·편집 명령을 빌린다. Release는 세부
// 내용 release 뒤에 창이 부른다. 행 요소는 그 뒤에도 격자가 다음 배치까지 쥐므로 행 delegate는 이
// 객체를 약하게 잡는다: Release 뒤나 이 객체가 사라진 뒤에 불리면(초점을 잃은 이름 칸의 확정 등)
// 아무것도 하지 않는다. 소유 스레드(편집기 UI 스레드) 전용이다.
//
// 사용 예(창):
//   auto layout = SharedPtr<MeshDetailsLayout>::TryMake(allocator, allocator);
//   if (auto started = layout.Value()->Start({.kind = kind, .document = document,
//                                             .commands = commands, .mesh = mesh});
//       !started) { return started; }
//   layouts_[0] = {.type = meshType, .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::
//                      CreateRaw(layout.Value().Get(), &MeshDetailsLayout::Customize)};
class MeshDetailsLayout final : public EnableSharedFromThis<MeshDetailsLayout>,
                                private DocumentListener,
                                private TransactionListener,
                                private TransactionClosingListener {
public:
    // 지우기 경고의 답이다(참이면 지운다).
    using ConfirmReply = MeshDialogReply;
    // 지우기 경고를 묻는 hook이다(시험 — 비었으면 MessageDialog OkCancel).
    using ConfirmHook = Delegate<void(ConfirmReply&&)>;
    // 닫기 물음의 답이다(참이면 닫아도 된다 — 셸 AssetEditorCloseReply와 같은 모양).
    using CloseReply = Delegate<void(bool)>;
    // 닫기 물음에서 누른 단추다(Yes·No·Cancel).
    using CloseAnswer = Delegate<void(ui::AppReturnType)>;
    // 닫기 물음을 묻는 hook이다(시험 — 비었으면 MessageDialog YesNoCancel).
    using CloseHook = Delegate<void(const Text& message, CloseAnswer&&)>;
    // LOD 지우기를 묻는 hook이다(시험 — 비었으면 MessageDialog YesNo).
    using RemoveLodHook = Delegate<void(const Text& message, ConfirmReply&&)>;
    // LOD 그룹의 두 물음(바꾸기 YesNo, LOD Import OkCancel)을 묻는 hook이다(시험 — 비었으면
    // MessageDialog).
    using LodGroupHook = Delegate<void(const Text& message, ConfirmReply&&)>;
    // 새 LOD 설정 에셋의 경로를 묻는 hook이다(시험 — 비었으면 경로 대화상자). folder와 name은
    // 처음에 보일 폴더와 이름이고, 고른 논리 경로를 답으로 부른다.
    using LodSettingsPathReply = Delegate<void(StringView path)>;
    using LodSettingsPathHook =
        Delegate<void(StringView folder, StringView name, LodSettingsPathReply&&)>;
    // 호스트 프로파일을 읽는 함수다. LOD 그룹 테이블을 얻는다.
    using ProfileReader = Delegate<Result<void>(TargetProfile& profile)>;

    struct StartArgs {
        MeshEditorKind kind = MeshEditorKind::Static;
        EditDocument* document = nullptr;
        EditCommands* commands = nullptr;
        ObjectHandle mesh{};
        // 이 종류의 메시 축소기가 있는지다(MeshTools IsStaticMeshReductionAvailable·
        // IsSkeletalMeshReductionAvailable — 거짓이면 축소 묶음이 없다, 9.2절 1).
        bool reductionAvailable = false;
        // LOD를 파일에서 가져오는 길이다(창이 쥔다 — Release까지 산다). null이면 그 행들이 꺼진다.
        MeshLodImport* lodImport = nullptr;
        // 알림을 띄울 창이다(Release까지 산다). null이면 로그만 남는다.
        AssetEditorWindow* window = nullptr;
        // 창의 미리보기 값이다(고른 LOD를 여기에 둔다 — Release까지 산다).
        MeshPreviewState* preview = nullptr;
        // 메시를 고치기 전에 알릴 확장들이다(Docs/Design/MeshModeling 3.4절 — 없어도 된다).
        MeshEditorExtensions* extensions = nullptr;
    };

    explicit MeshDetailsLayout(Allocator& allocator) noexcept;
    ~MeshDetailsLayout() noexcept;

    MeshDetailsLayout(const MeshDetailsLayout&) = delete;
    MeshDetailsLayout& operator=(const MeshDetailsLayout&) = delete;

    // 문서 구독을 건다. 오류: 문서·편집 명령·메시·미리보기 값이 없음 InvalidArgument, 이미 시작함
    // AlreadyExists, 구독 오류.
    Result<void> Start(const StartArgs& args) noexcept;
    // 문서 구독을 풀고 열린 물음을 답 없이 닫는다(두 번째는 아무것도 하지 않는다).
    void Release() noexcept;

    // 인스턴스 배치 함수다(짓기마다 — 8.2절 4).
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;

    void SetConfirmDeleteHook(ConfirmHook&& hook) noexcept {
        confirmDelete_ = Move(hook);
    }

    void SetCloseHook(CloseHook&& hook) noexcept {
        closeHook_ = Move(hook);
    }

    void SetRemoveLodHook(RemoveLodHook&& hook) noexcept {
        removeLodHook_ = Move(hook);
    }

    void SetLodGroupHook(LodGroupHook&& hook) noexcept {
        lodGroupHook_ = Move(hook);
    }

    void SetLodSettingsPathHook(LodSettingsPathHook&& hook) noexcept {
        lodSettingsPathHook_ = Move(hook);
    }

    // LOD 그룹이 처음 필요할 때 한 번 부르고 결과를 창이 닫힐 때까지 쓴다. Start 뒤, 세부를 짓기
    // 전에 준다. 주지 않으면 LOD Group 콤보에 None과 메시의 지금 그룹만 있다. Release가 놓는다.
    void SetProfileReader(ProfileReader&& reader) noexcept {
        profileReader_ = Move(reader);
    }

    // ---- 행이 부르는 동작(시험도 부른다 — 8.3절 6 표) ----

    // 끝에 기본 슬롯 하나를 더한다.
    void AddSlot() noexcept;
    // 슬롯 slot을 지운다(CanDeleteSlot이 거짓이면 Warning — 단추가 꺼져 있다). 창에서 처음이면
    // 경고를 묻고, 답하기 전에 문서가 바뀌었으면 Warning 뒤 지우지 않는다(번호가 다른 슬롯일 수
    // 있다).
    void DeleteSlot(uint32 slot) noexcept;
    // 슬롯 이름을 text로(빈 글 = None).
    void RenameSlot(uint32 slot, StringView text) noexcept;
    // 머티리얼을 바꾼다(이름 채우기 — 8.3절 8).
    void SetSlotMaterial(uint32 slot, ObjectHandle material) noexcept;
    void SetSlotOverlay(uint32 slot, ObjectHandle material) noexcept;
    // 되돌리기 화살표: 머티리얼이 있으면 null을 쓴다.
    void ResetSlot(uint32 slot) noexcept;
    void CopySlot(uint32 slot) noexcept;
    void PasteSlot(uint32 slot) noexcept;
    void CopyList() noexcept;
    void PasteList() noexcept;

    // ---- 섹션 행이 부르는 동작(시험도 부른다 — 8.6절 5) ----

    // 섹션 체크 값이다(스킨 메시는 CastShadow·VisibleInRayTracing만 보인다).
    enum class SectionFlag : uint8 {
        CastShadow,
        EnableCollision,
        VisibleInRayTracing,
        AffectDistanceFieldLighting,
        ForceOpaque,
    };

    // 섹션이 쓸 슬롯을 바꾼다: 정적 메시는 섹션 정보 materialIndex, 스킨 메시는 그 LOD
    // lodMaterialMap(기본 슬롯이면 -1)이다. 천에 묶인 섹션·원본을 읽지 못한 LOD·없는 슬롯이면
    // Warning이다(콤보가 꺼져 있다).
    void SetSectionSlot(uint32 lod, uint32 section, uint32 slot) noexcept;
    void SetSectionFlag(uint32 lod, uint32 section, SectionFlag flag, bool on) noexcept;
    // 섹션을 cloth번 천의 clothLod번 LOD에 묶는다(스킨 메시 — MeshDetailsCloth.cpp, 12.4절 1).
    // NoCloth면 끊기만 하고, 다른 천에 묶여 있으면 끊고 묶는다. 지금과 같으면 기록이 없다. 묶지
    // 못하면 끊은 상태로 남고 Warning과 알림이다(MXC3). 콤보가 꺼진 섹션·없는 천이면 Warning이다.
    void SetSectionCloth(uint32 lod, uint32 section, uint32 cloth, uint32 clothLod) noexcept;
    // Generate Up To 값이다(-1 = 제한 없음, 그 밖은 lod 이상 127 이하 — 벗어나면 Warning).
    void SetGenerateUpTo(uint32 lod, uint32 section, int32 value) noexcept;
    // Recompute Tangents 항목 번호다(0 끔, 1 마스크 없음, 2–4 빨강·초록·파랑 마스크 — UE
    // SetCurrentRecomputeTangentsSetting).
    void SetRecomputeTangents(uint32 lod, uint32 section, uint32 choice) noexcept;
    // 문맥 메뉴 Enable·Disable이다(스킨 메시).
    void SetSectionEnabled(uint32 lod, uint32 section, bool enabled) noexcept;
    void CopySection(uint32 lod, uint32 section) noexcept;
    void PasteSection(uint32 lod, uint32 section) noexcept;
    void CopySections(uint32 lod) noexcept;
    void PasteSections(uint32 lod) noexcept;

    // ---- LOD Picker가 부르는 동작(시험도 부른다 — 8.7절 1·2) ----
    //
    // 고른 LOD·Custom·LOD별 체크는 창 수명 동안 산다(문서 값이 아니라 실행 취소 대상이 아니다).
    // 바뀌면 보기를 다시 짓는다.

    // "Auto (LOD 0)"의 번호다.
    static constexpr int32 AutoLod = MeshPreviewState::AutoLod;

    // 보일 LOD를 고른다(AutoLod 또는 LOD 번호). Custom이 켜져 있거나 없는 LOD면 Warning이다.
    void SelectLod(int32 lod) noexcept;
    // Custom을 켜거나 끈다. 켜면 고른 LOD는 AutoLod로 돌아간다.
    void SetCustomLods(bool on) noexcept;
    // Custom에서 LOD lod를 보일지다. Custom이 꺼져 있거나 없는 LOD면 Warning이다.
    void SetLodChecked(uint32 lod, bool checked) noexcept;

    int32 SelectedLod() const noexcept {
        return preview_ != nullptr ? preview_->Lod() : AutoLod;
    }

    bool IsCustomLods() const noexcept {
        return customLods_;
    }

    // LOD별 체크다(처음에는 모두 참 — 없던 LOD도 참).
    bool IsLodChecked(uint32 lod) const noexcept;
    // LOD lod 범주가 보이는지다(Custom이면 체크한 LOD, 아니면 고른 LOD).
    bool IsLodShown(uint32 lod) const noexcept;

    // ---- LOD 설정(MeshDetailsBuild.cpp·MeshDetailsStaged.cpp — 9.4–9.6·19.5절, 시험도 부른다)
    // ----
    //
    // 정적 메시의 빌드·축소·Polyte 설정, 스킨 메시의 축소 설정, LOD 수는 고칠 때마다 메시에 쓰지
    // 않고 모았다가 ApplyChanges가 한 번에 쓴다(UE FLevelOfDetailSettingsLayout·
    // FNaniteSettingsLayout). 모은 값은 창 수명 동안 살고 실행 취소 대상이 아니다. 메시의 그 값이
    // 밖에서 바뀌면 버린다(Warning). 스킨 메시의 빌드 설정은 경로 행이 바로 쓴다.

    // LOD lod의 빌드 칸이 보일 값이다(모은 값, 없으면 메시 값). 빌드 설정이 없는 LOD(원본 없음·
    // 스킨 메시)면 null이다. 다음 문서 변경·다시 짓기·모으기까지 유효하다.
    const MeshBuildSettings* FindBuild(uint32 lod) const noexcept;
    bool IsBuildStaged(uint32 lod) const noexcept;
    // LOD lod의 빌드 설정을 value로 모은다(메시 값과 같으면 모은 것을 지운다). 거짓이면 그대로다:
    // 빌드 설정이 없는 LOD·읽기 전용 문서(Warning), 빌드가 받지 않는 buildScale 성분(로그 없음 —
    // 칸이 앞 값으로 돌아간다).
    bool StageBuild(uint32 lod, const MeshBuildSettings& value) noexcept;

    // 정적 메시 LOD lod의 축소 칸이 보일 값이다(모은 값, 없으면 메시 값). 축소 설정이 없는
    // LOD·스킨 메시면 null이다. 유효한 동안은 FindBuild와 같다.
    const MeshReductionSettings* FindReduction(uint32 lod) const noexcept;
    // 스킨 메시의 FindReduction이다(정적 메시면 null).
    const SkeletalMeshReductionSettings* FindSkeletalReduction(uint32 lod) const noexcept;
    bool IsReductionStaged(uint32 lod) const noexcept;
    // LOD lod의 축소 설정을 모은다(규칙은 StageBuild와 같다 — 거절은 Warning).
    bool StageReduction(uint32 lod, const MeshReductionSettings& value) noexcept;
    bool StageSkeletalReduction(uint32 lod, const SkeletalMeshReductionSettings& value) noexcept;
    // Polyte 칸이 보일 값이다. 스킨 메시면 null이다.
    const VirtualGeometrySettings* FindPolyte() const noexcept;
    // Polyte 설정이나 높이 그림 목록을 모았는지다(함께 적용한다).
    bool IsPolyteStaged() const noexcept;
    bool StagePolyte(const VirtualGeometrySettings& value) noexcept;

    // 높이 그림 하나의 값이다(StaticMesh::displacementMaps의 원소 — 번호가 머티리얼 슬롯이다).
    struct DisplacementEntry {
        // 손상된 에셋의 NaN도 바뀌지 않았으면 같다고 본다.
        bool operator==(const DisplacementEntry& other) const noexcept;

        // 텍스처의 에셋 id다. 적용할 때 연다.
        AssetId texture{};
        // id를 알 수 없는 참조다(texture가 비었을 때만 있고, 고치지 않는 한 그대로 쓴다).
        ObjectHandle unknown{};
        float magnitude = 0.0f;
        float center = 0.0f;
    };

    // 고칠 수 있는 높이 그림 수의 상한이다. 넘는 메시는 기본 필드 행으로 보인다.
    static constexpr usize MaxDisplacementMaps = 128;

    // Displacement Maps 묶음이 보일 목록이다(모은 목록, 없으면 메시의 것 — 스킨 메시는 빈다,
    // MeshDetailsDisplacement.cpp, 18.7절 7). 유효한 동안은 FindBuild와 같다.
    Span<const DisplacementEntry> FindDisplacementMaps() const noexcept;
    bool AreDisplacementMapsStaged() const noexcept {
        return displacementStaged_;
    }

    // 목록을 maps로 모은다(메시 값과 같으면 모은 것을 지운다). 텍스처는 열지 않는다. 거짓이면
    // 그대로다: 스킨 메시·읽기 전용 문서·상한을 넘는 수·유한하지 않은 값·할당 실패(모두 Warning).
    bool StageDisplacementMaps(Span<const DisplacementEntry> maps) noexcept;
    // 원소 하나를 고친 목록을 모은다. 없는 번호면 Warning이다. 더하기는 끝에, 끼워 넣기는 index
    // 앞에 빈 원소를, 복제는 index 바로 뒤에 같은 원소를 둔다.
    void AddDisplacementMap() noexcept;
    void InsertDisplacementMap(uint32 index) noexcept;
    void DuplicateDisplacementMap(uint32 index) noexcept;
    void RemoveDisplacementMap(uint32 index) noexcept;
    void ClearDisplacementMaps() noexcept;

    // Number of LODs 칸이 보일 수다(모은 수, 없으면 메시의 LOD 수).
    uint32 ShownLodCount() const noexcept;
    bool IsLodCountStaged() const noexcept;
    // LOD 수를 모은다(1–MaxLods()로 자른다. 지금 수와 같으면 모은 것을 지운다). LOD가 없는 메시·
    // 축소기가 없는 스킨 메시·읽기 전용 문서면 Warning 뒤 거짓이다.
    bool StageLodCount(uint32 count) noexcept;
    // 이 종류의 메시가 가질 수 있는 LOD 수다(StaticMeshMaxLods·SkeletalMeshMaxLods).
    uint32 MaxLods() const noexcept;

    // 적용할 것의 갈래다. LOD Settings·빌드·축소의 단추는 Lods, Polyte 범주의 단추는 Polyte를 쓴다.
    enum class ApplyScope : uint8 {
        // 빌드·축소 설정과 LOD 수다.
        Lods,
        Polyte,
        All,
    };

    // 적용할 것이 있는지다(UE IsApplyNeeded).
    bool IsApplyNeeded(ApplyScope scope = ApplyScope::All) const noexcept;
    // scope의 모은 값을 메시에 쓴다(실행 취소 하나). 쓸 것이 없으면 참이다. 실패하면 Warning 뒤
    // 거짓이고 모은 값은 그대로다.
    bool ApplyChanges(ApplyScope scope = ApplyScope::All) noexcept;

    // 미리보기가 그리는 쿠킹 결과의 LOD 하나다.
    struct BuiltLod {
        uint32 triangles = 0;
        uint32 vertices = 0;
        float screenSize = 0.0f;
    };

    // 새로 그리기 시작한 쿠킹 결과를 알린다(창이 부른다 — 18.6절 2). LOD 머리의 수와 화면 크기 자동
    // 계산을 끌 때의 값이 이것이다. LOD 수가 지금 메시와 다르면 쓰지 않는다.
    void SetBuiltLods(Span<const BuiltLod> lods) noexcept;
    // 그 결과가 지금 메시의 것인지 답한다. 거짓이면 화면 크기를 옮기지 않는다(LOD 머리의 수는 앞
    // 결과의 것이어도 보인다). 걸지 않으면 LOD 수만 본다.
    using BuiltLodsCurrent = Delegate<bool()>;
    void SetBuiltLodsCurrent(BuiltLodsCurrent&& current) noexcept;
    // LOD 머리에 보일 쿠킹 결과다. 결과의 LOD 수가 다르면 null이다.
    const BuiltLod* FindBuiltLod(uint32 lod) const noexcept;
    // 닫기 전에 물을 것이 있는지다(적용할 것이 있고 문서를 고칠 수 있다 — 9.7절 2).
    bool HasUnapplied() const noexcept;
    // 모은 값을 적용할지 from이 붙은 창 위에 묻는다(MeshDetailsClose.cpp — 9.7절). reply는 답이
    // 정해졌을 때 한 번 부른다: Yes는 적용이 성공했나, No는 참(모은 값은 버리지 않는다), Cancel·
    // Escape·창 X는 거짓이다. 물을 것이 없으면 묻지 않고 바로 참이다. 묻는 동안 Release하면 물음을
    // 닫고 부르지 않는다. 오류(reply를 부르지 않는다): 시작하지 않음 NotReady, 다른 물음이 열려
    // 있음 Busy, 에셋 이름 읽기·대화상자 오류.
    Result<void> AskBeforeClose(const ui::Element& from, CloseReply&& reply) noexcept;
    // 원본 LOD lod를 지울지 묻고 Yes면 지운다(MeshDetailsRemoveLod.cpp, 9.8·19.6절). LOD 0이거나
    // 없는 번호면 Warning이다. 답하기 전에 문서가 바뀌었으면 Warning 뒤 지우지 않는다. 다른 물음이
    // 열려 있으면 아무 일도 하지 않는다.
    void RemoveLod(uint32 lod) noexcept;
    // 스킨 메시 LOD lod가 가진 형상을 지울지 묻고 Yes면 지운다(그 뒤 다른 LOD를 줄여 만든다). 지울
    // 형상이 없거나 축소기가 없으면 Warning이다. 그 밖의 규칙은 RemoveLod와 같다.
    void RemoveLodGeometry(uint32 lod) noexcept;
    // 빈 원본을 가진 LOD를 끝에 더한다(self-test가 쓴다).
    bool AddSourceLod() noexcept;
    // 화면 크기 자동 계산을 켜거나 끈다(끄면 쿠킹 결과의 값을 각 LOD에 옮긴다). 줄인 LOD가 있는데
    // 결과가 아직 없으면 Warning과 알림 뒤 그대로다.
    void SetAutoScreenSize(bool automatic) noexcept;
    // 정적 메시의 LOD 그룹을 name으로 바꾼다(빈 글 = None). 그룹이면 기본값이 LOD 설정을 덮으므로
    // 먼저 묻고, 모아 둔 LOD 설정을 버린다. None은 묻지 않고 이름만 지운다. 답하기 전에 메시가
    // 바뀌었으면 Warning 뒤 그대로다. 테이블에 없는 이름은 Warning이다.
    void ChooseLodGroup(StringView name) noexcept;
    // 스킨 메시의 LOD 설정 에셋을 asset으로 바꾸고 그 값을 LOD에 쓴다(실행 취소 하나). null이면
    // 참조만 지우고 값은 남긴다. 지금과 같으면 아무 일도 하지 않는다. 고칠 수 없는 문서나 정적
    // 메시면 Warning이다.
    void SetLodSettings(ObjectHandle asset) noexcept;
    // 메시의 LOD 값으로 새 LOD 설정 에셋을 만들어 지정한다. 경로를 먼저 묻는다. 이미 쓰는 경로면
    // 알리고 만들지 않는다. LOD가 없거나 고칠 수 없는 메시면 Warning이다.
    void GenerateLodSettings() noexcept;
    // 메시의 LOD 설정 에셋이다. 없거나 정적 메시면 null이다.
    ObjectHandle LodSettingsAsset() const noexcept;
    // LOD lod의 값을 LOD 설정 에셋이 정하는지다. 그 LOD의 축소 설정과 LOD Info는 고칠 수 없다.
    bool IsLodLocked(uint32 lod) const noexcept;
    // 문서를 고칠 수 있는지다(읽기 전용이 아니다).
    bool CanEdit() const noexcept;

    // ---- 읽기(행·시험) ----

    // 마지막 짓기에서 받은 행 재료다(짓기 전에는 빈 값). 다음 짓기까지 유효하다.
    const InspectorRowUi& RowUi() const noexcept {
        return rowUi_;
    }

    // asset 대표 객체의 에셋 이름(논리 경로 끝)을 out에 쓴다. 오류: 세부를 짓기 전 NotReady, 열린
    // 패키지의 객체가 아님 NotFound, 할당의 오류.
    Result<void> AssetNameOf(ObjectHandle asset, String& out) const noexcept;

    // 섹션 슬롯을 모르는 값이다(원본을 읽지 못한 LOD의 이름 대응 섹션).
    static constexpr uint32 UnknownSlot = NumericLimits<uint32>::Max();
    // 천에 묶이지 않은 섹션의 천 번호다.
    static constexpr uint32 NoCloth = NumericLimits<uint32>::Max();

    // 섹션 하나의 지금 값이다(마지막 모양). info.materialIndex는 쓰지 않는다 — 슬롯은 slot이다.
    struct SectionState {
        uint32 slot = UnknownSlot;
        // lodMaterialMap 덮어쓰기를 뺀 슬롯이다(정적 메시는 slot과 같다).
        uint32 defaultSlot = UnknownSlot;
        // 묶인 천 번호와 그 천의 LOD 번호다(그 LOD clothBindings — 묶이면 슬롯을 바꿀 수 없다).
        uint32 cloth = NoCloth;
        uint32 clothLod = 0;
        // 슬롯의 머티리얼이다(행 검색 글 — 모르는 슬롯·없는 슬롯은 빈 값).
        ObjectHandle material{};
        MeshSectionInfo info{};
    };

    uint32 LodCount() const noexcept;
    uint32 SectionCount(uint32 lod) const noexcept;
    // 없는 LOD·섹션이면 null이다. 다음 문서 변경·다시 짓기까지 유효하다.
    const SectionState* FindSection(uint32 lod, uint32 section) const noexcept;
    // 섹션 슬롯을 바꿀 수 있는지다(콤보 켜짐).
    bool CanChangeSectionSlot(uint32 lod, uint32 section) const noexcept;
    // 섹션의 천을 바꿀 수 있는지다(콤보 켜짐): 스킨 메시, 원본을 읽은 LOD, 켜진 섹션, 고칠 수 있는
    // 문서.
    bool CanChangeSectionCloth(uint32 lod, uint32 section) const noexcept;

    uint32 SlotCount() const noexcept;
    // 슬롯을 쓰는 섹션이 있는지다(마지막 모양 — 8.5절 사용 표).
    bool IsSlotUsed(uint32 slot) const noexcept;
    // 슬롯을 지울 수 있는지다: 쓰는 섹션이 없고 모든 LOD의 원본을 읽었다(읽지 못한 LOD가 있으면
    // 쓰는지 알 수 없다).
    bool CanDeleteSlot(uint32 slot) const noexcept;
    // 덧씌움 줄이 보이는지다(CVar 또는 값 — 8.3절 5).
    bool IsOverlayShown(uint32 slot) const noexcept;
    // 원본을 연 수다(시험 — 이름 바꾸기가 원본을 다시 열지 않음).
    uint32 SourceLoads() const noexcept {
        return sourceLoads_;
    }

private:
    // 묶음 슬롯 이름을 정하는 원본 정체다: 위상과 묶음 속성 MaterialSlotName의 bulk 내용(이름은
    // 위상과 다른 bulk라 이름만 바뀐 원본은 위상이 같다)이다.
    struct SourceKey {
        bool SameContent(const SourceKey& other) const noexcept {
            return groups == other.groups && hasNames == other.hasNames &&
                   topology.SameContent(other.topology) && names.SameContent(other.names);
        }

        BulkDataRef topology{};
        BulkDataRef names{};
        bool hasNames = false;
        uint32 groups = 0;
    };

    // 한 원본 LOD의 기억한 묶음 슬롯 이름이다.
    struct LodNames {
        explicit LodNames(Allocator& allocator) noexcept : names(allocator) {
        }

        bool loaded = false;
        // 거짓이면 이 원본을 읽지 못했다(원본이 바뀔 때까지 다시 열지 않는다).
        bool readable = false;
        SourceKey key{};
        Array<String> names;
    };

    // 원본 LOD 하나의 지금 값이다.
    struct LodState {
        explicit LodState(Allocator& allocator) noexcept
            : importRoot(allocator), importPath(allocator), sections(allocator) {
        }

        // 생성 LOD인지다(Mesh 모듈 IsStaticMeshLodGenerated·IsSkeletalMeshLodGenerated).
        bool generated = false;
        bool hasSource = false;
        // LOD가 가진 형상(원본이나 baked 원본)이 있는지다(Remove Geometry가 켜진다).
        bool hasGeometry = false;
        // 섹션이 읽는 원본 자료가 있는지·그 자료를 읽었는지다.
        bool hasData = false;
        bool readable = false;
        // 축소·빌드 설정 행이 있는지다(8.7절 4 — 정적 메시의 축소는 18.3절 1, 빌드는 원본이 있으면
        // 참이다).
        bool showsReduction = false;
        bool showsBuild = false;
        // 정적 메시의 빌드 설정이다(스킨 메시는 경로 행이 직접 읽으므로 기본값 그대로다).
        MeshBuildSettings build{};
        // 축소 설정이다(메시 종류의 것만 찬다).
        MeshSettingValues settings{};
        // 섹션이 읽는 원본의 삼각형 수다.
        uint32 triangles = 0;
        // 기록된 원본 파일이다(MeshLodImportFile — 파일 이름 칸과 Reimport 단추가 보인다).
        String importRoot;
        String importPath;
        Array<SectionState> sections;
    };

    // 천 LOD 하나의 통계다(UE UClothingAssetCommon::GetStats).
    struct ClothLodStats {
        bool operator==(const ClothLodStats&) const noexcept = default;

        uint32 simulatedVertices = 0;
        uint32 fixedVertices = 0;
        uint32 triangles = 0;
        uint32 boneWeights = 0;
    };

    // 천 하나의 지금 값이다.
    struct ClothState {
        explicit ClothState(Allocator& allocator) noexcept : lods(allocator) {
        }

        Name name;
        Array<ClothLodStats> lods;
    };

    // 메시의 지금 모양이다.
    struct Shape {
        explicit Shape(Allocator& allocator) noexcept
            : used(allocator), overlay(allocator), lods(allocator), cloths(allocator),
              displacement(allocator) {
        }

        // 행 구성이 같은지다(다르면 다시 짓는다 — 섹션 머티리얼은 행 검색 글이라 본다). 슬롯 사용·
        // 섹션 슬롯·플래그처럼 살아 있는 요소에 맞출 수 있는 값은 보지 않는다(SyncWidgets).
        bool SameRows(const Shape& other) const noexcept;

        uint32 slots = 0;
        // 모든 LOD의 원본을 읽어 used가 완전한지다.
        bool usageKnown = true;
        // 충돌에 쓰는 LOD 번호다(정적 메시 lodForCollision — 그 LOD만 Enable Collision이 켜진다).
        int32 collisionLod = 0;
        // 화면 크기를 자동으로 정하는지다(정적 메시).
        bool autoScreenSize = false;
        // LOD 그룹 이름이다(정적 메시).
        Name lodGroup;
        // 정적 메시의 Polyte 설정이다.
        MeshSettingValues polyte{};
        Array<bool> used;
        Array<bool> overlay;
        Array<LodState> lods;
        // 메시의 천이다(정적 메시는 빈다).
        Array<ClothState> cloths;
        // 정적 메시의 높이 그림이다.
        Array<DisplacementEntry> displacement;
    };

    // Highlight·Isolate 체크가 가리키는 섹션이나 슬롯이다(slot이면 lod는 쓰지 않는다).
    struct MarkTarget {
        uint32 lod = 0;
        uint32 index = 0;
        bool slot = false;
    };

    // 행 하나의 살아 있는 Highlight·Isolate 체크다(약한 참조).
    struct MarkWidgets {
        WeakPtr<ui::CheckBox> highlight;
        WeakPtr<ui::CheckBox> isolate;
    };

    // 슬롯 행의 살아 있는 요소다(마지막으로 만든 것 — 약한 참조).
    struct SlotWidgets {
        MarkWidgets marks;
        WeakPtr<InspectorObjectEntryBox> material;
        WeakPtr<InspectorObjectEntryBox> overlay;
        WeakPtr<ui::EditableTextBox> name;
        WeakPtr<ui::Button> remove;
        // 텍스처 메뉴 단추와 그 켜짐을 정한 머티리얼이다(8.7.1절).
        WeakPtr<ui::ComboButton> textures;
        ObjectHandle texturesMaterial{};
        // 다음 프레임에 단추를 맞출 예약이다(DeferTextures).
        SharedPtr<ui::UiTimer> texturesTimer;
        // 마지막으로 맞춘 문서 값이다(칸 글이 이것과 다르면 편집 중이다).
        Name shownName;
    };

    static constexpr usize SectionFlagCount = 5;

    // 섹션 행의 살아 있는 요소다(마지막으로 만든 것 — 약한 참조, 그 종류에 없는 칸은 빈다).
    struct SectionWidgets {
        MarkWidgets marks;
        WeakPtr<InspectorObjectEntryBox> material;
        WeakPtr<ui::ComboButton> slot;
        WeakPtr<ui::TextLabel> slotText;
        // "Material Slot" 이름표다(콤보와 같은 툴팁).
        WeakPtr<ui::TextLabel> slotLabel;
        WeakPtr<ui::ComboButton> cloth;
        WeakPtr<ui::TextLabel> clothText;
        WeakPtr<ui::TextLabel> recomputeText;
        // SectionFlag 차례다.
        WeakPtr<ui::CheckBox> flags[SectionFlagCount];
        WeakPtr<ui::CheckBox> generate;
        WeakPtr<ui::NumericEntryBox> generateUpTo;
        // 마지막으로 맞춘 Generate Up To 값이다(글자 모드 칸의 글이 이것과 다르면 편집 중이다).
        int32 shownUpTo = -1;
    };

    // 모은 빌드 설정 하나다. base는 모으기 시작할 때의 메시 값이다.
    struct StagedBuild {
        uint32 lod = 0;
        MeshBuildSettings base{};
        MeshBuildSettings value{};
    };

    // 빌드 묶음의 설정 행 수다(Apply Changes 행은 뺀다).
    static constexpr usize BuildRowCount = 16;

    // LOD 하나의 빌드 묶음의 살아 있는 요소다(마지막으로 만든 것 — 약한 참조, 행마다 그 종류의
    // 칸만 찬다).
    struct BuildWidgets {
        WeakPtr<ui::CheckBox> flags[BuildRowCount];
        WeakPtr<ui::NumericEntryBox> numbers[BuildRowCount];
        WeakPtr<ui::VectorInputBox> scale;
        WeakPtr<ui::Button> apply;
        // LOD를 지우는 단추와 스킨 메시의 형상을 지우는 단추다(빌드 묶음 밖 — LOD 범주 끝).
        WeakPtr<ui::Button> removeLod;
        WeakPtr<ui::Button> removeGeometry;
        // 마지막으로 맞춘 값이다(치던 글이 이것과 같으면 아직 고치지 않은 글이다).
        MeshBuildSettings shown{};
    };

    // ---- 축소·Polyte 설정(MeshDetailsStaged.cpp — 18.3–18.7·19.5절) ----
    //
    // 묶음들은 행 테이블(MeshStagedSettings.h)만 다르다. target은 축소 설정의 LOD 번호이거나
    // PolyteTarget이다.

    // LOD가 될 수 없는 번호다.
    static constexpr uint32 PolyteTarget = NumericLimits<uint32>::Max() - 1;
    // 묶음이 없는 번호다(모으기가 거절한다).
    static constexpr uint32 NoTarget = NumericLimits<uint32>::Max();

    // 모은 묶음 하나다. base는 모으기 시작할 때의 메시 값이다.
    struct StagedSettings {
        uint32 target = 0;
        MeshSettingValues base{};
        MeshSettingValues value{};
    };

    struct StagedCount {
        uint32 base = 0;
        uint32 value = 0;
    };

    // 묶음 하나의 살아 있는 요소다(마지막으로 만든 것 — 약한 참조, 행마다 그 종류의 칸만 찬다).
    struct SettingWidgets {
        WeakPtr<ui::CheckBox> checks[MeshSettingMaxRows];
        WeakPtr<ui::NumericEntryBox> numbers[MeshSettingMaxRows];
        WeakPtr<ui::TextComboBox> choices[MeshSettingMaxRows];
        WeakPtr<ui::Button> apply;
        // 마지막으로 맞춘 값이다.
        MeshSettingValues shown{};
        // 마지막 짓기가 본 행 구성이다(SettingLayoutOf). 값이 이것을 바꾸면 다시 짓는다.
        uint32 layout = 0;
        bool built = false;
    };

    // 높이 그림 하나의 살아 있는 요소다.
    struct DisplacementWidgets {
        WeakPtr<InspectorAssetEntryBox> texture;
        // Magnitude, Center 차례다(DisplacementNumber).
        WeakPtr<ui::NumericEntryBox> numbers[2];
        WeakPtr<ui::MenuAnchor> menu;
        // 마지막으로 맞춘 값이다.
        DisplacementEntry shown{};
    };

    // Displacement Maps 묶음의 살아 있는 요소다.
    struct DisplacementListWidgets {
        explicit DisplacementListWidgets(Allocator& allocator) noexcept : maps(allocator) {
        }

        void Reset() noexcept {
            built = false;
            add = {};
            clear = {};
            maps.Clear();
        }

        // 묶음을 지었는지다(거짓이면 기본 필드 행이거나 다시 짓기를 기다린다).
        bool built = false;
        WeakPtr<ui::Button> add;
        WeakPtr<ui::Button> clear;
        Array<DisplacementWidgets> maps;
    };

    // LOD 범주 머리의 살아 있는 글이다.
    struct HeaderWidgets {
        WeakPtr<ui::TextLabel> triangles;
        WeakPtr<ui::TextLabel> vertices;
    };

    MeshSettingGroup GroupOf(uint32 target) const noexcept;
    // 묶음 끝에 Apply Changes 행이 있는지다(스킨 메시의 축소 묶음은 LOD 단추 행에 있다).
    bool HasApplyRow(uint32 target) const noexcept;

    // shape에서 target의 저장된 값이다(그 묶음이 없으면 null).
    const MeshSettingValues* StoredSettings(const Shape& shape, uint32 target) const noexcept;
    // 칸이 보일 값이다(모은 값, 없으면 저장된 값).
    const MeshSettingValues* FindSettings(uint32 target) const noexcept;
    bool IsSettingsStaged(uint32 target) const noexcept;
    bool StageSettings(uint32 target, const MeshSettingValues& value) noexcept;
    SettingWidgets* FindSettingWidgets(uint32 target) noexcept;
    void SyncSettings(uint32 target) noexcept;
    // 칸의 수 범위다(필드 메타데이터에 칸의 배율을 곱한 값 — Base LOD의 위는 LOD가 정한다).
    struct SettingRange {
        Optional<double> low;
        Optional<double> high;
    };
    SettingRange RangeOf(uint32 target, const MeshSettingRow& row) const noexcept;
    // 칸이 보일 수다(저장된 값이 범위 밖이면 칸처럼 자른다).
    double BoxSetting(uint32 target, const MeshSettingRow& row,
                      const MeshSettingValues& values) const noexcept;
    // target의 보이는 행을 rows에 더하고 widgets에 행 구성을 적는다(있으면 Apply Changes 행까지).
    Result<void> AppendSettingRows(uint32 target, Array<InspectorCustomRow>& rows) noexcept;
    // AppendSettingRows가 더할 행 수다.
    usize SettingRowCount(uint32 target) const noexcept;
    Result<void> AddReductionGroup(InspectorLayoutBuilder& layout, StringView category,
                                   uint32 lod) noexcept;
    // Polyte Settings 범주다(정적 메시). 행 자리가 모자라면 Warning 뒤 기본 필드 행이 남는다.
    Result<void> AddPolyteCategory(InspectorLayoutBuilder& layout, usize& rowsLeft) noexcept;

    // ---- 높이 그림(MeshDetailsDisplacement.cpp — 18.7절 7) ----

    // 높이 그림의 수 필드다.
    enum class DisplacementNumber : uint8 {
        Magnitude,
        Center,
    };
    // 높이 그림 메뉴의 동작이다.
    using DisplacementAction = void (MeshDetailsLayout::*)(uint32);

    // Polyte 행이 켜지는지다: 문서를 고칠 수 있고 모은 enabled가 참이다.
    bool CanEditPolyte() const noexcept;
    // 두 목록의 값이 모두 같은지다.
    static bool AreDisplacementMapsEqual(Span<const DisplacementEntry> left,
                                         Span<const DisplacementEntry> right) noexcept;
    // 메시 mesh의 높이 그림을 out에 읽는다(텍스처는 handle로만 적는다 — Borrow 동안 부른다). 오류:
    // 할당 실패.
    static Result<void> CopyDisplacementMaps(const StaticMesh& mesh,
                                             Array<DisplacementEntry>& out) noexcept;
    // maps의 handle을 에셋 id로 바꾼다. 모르는 참조는 handle로 남는다(Borrow 밖에서 부른다).
    void IdentifyDisplacementTextures(Array<DisplacementEntry>& maps) const noexcept;
    // maps의 텍스처를 out에 연다(빈 텍스처는 빈 handle). 오류: 에셋 문맥 없음 NotReady, 텍스처가
    // 아님 TypeMismatch, 패키지 열기·할당의 오류.
    Result<void> OpenDisplacementTextures(Span<const DisplacementEntry> maps,
                                          Array<ObjectHandle>& out) const noexcept;
    // 메시에 maps를 쓴다(textures는 OpenDisplacementTextures가 채운 것 — 바꿨으면 참).
    Result<bool> WriteDisplacementMaps(StaticMesh& mesh, Span<const DisplacementEntry> maps,
                                       Span<const ObjectHandle> textures) const noexcept;
    // 묶음이 쓰는 사용자 정의 행 수다.
    usize DisplacementRowCount() const noexcept;
    Result<void> AddDisplacementGroups(InspectorLayoutBuilder& layout,
                                       StringView category) noexcept;
    Result<void> AddDisplacementGroup(InspectorLayoutBuilder& layout, StringView category,
                                      uint32 index) noexcept;
    Result<SharedPtr<ui::Element>> MakeDisplacementHeader(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeDisplacementElementHeader(Allocator& allocator,
                                                                 uint32 index) noexcept;
    Result<SharedPtr<ui::Element>> MakeDisplacementMenu(ui::MenuAnchor& anchor, uint32 generation,
                                                        uint32 index) noexcept;
    Result<SharedPtr<ui::Element>> MakeDisplacementTexture(Allocator& allocator,
                                                           uint32 index) noexcept;
    Result<SharedPtr<ui::Element>> MakeDisplacementNumber(Allocator& allocator, uint32 index,
                                                          DisplacementNumber number) noexcept;
    // 지금 행 구성의 원소인지다. 거짓이면 앞 판의 칸이다.
    bool IsDisplacementCurrent(uint32 generation, uint32 index) const noexcept;
    // 메뉴 항목이 원소 index에 action을 한다.
    Delegate<void()> DisplacementEdit(uint32 generation, uint32 index,
                                      DisplacementAction action) noexcept;
    // 원소를 더 둘 수 있고 고칠 수 있는지다.
    bool CanAddDisplacementMap() const noexcept;
    void CommitDisplacementTexture(uint32 generation, uint32 index, AssetId texture) noexcept;
    // box가 살아 있는 칸이 아니면 모으지 않는다.
    void CommitDisplacementNumber(uint32 generation, uint32 index, DisplacementNumber number,
                                  const WeakPtr<ui::NumericEntryBox>& box, double value) noexcept;
    // 모은 목록만 지운다.
    void ClearStagedDisplacement() noexcept;
    // 살아 있는 요소를 지금 목록에 맞춘다. 원소 수가 달라졌으면 다시 짓는다.
    void SyncDisplacement() noexcept;

    Result<SharedPtr<ui::Element>> MakeSettingCell(Allocator& allocator, uint32 target,
                                                   usize row) noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingCheck(Allocator& allocator, uint32 target,
                                                    usize row) noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingNumber(Allocator& allocator, uint32 target,
                                                     usize row) noexcept;
    Result<SharedPtr<ui::Element>> MakeSettingChoice(Allocator& allocator, uint32 target,
                                                     usize row) noexcept;
    // 행 row의 칸 값 shown을 모은다. 받지 않으면 칸을 지금 값으로 되돌린다.
    void CommitSetting(uint32 target, usize row, double shown) noexcept;
    void CommitSettingNumber(uint32 target, usize row, const WeakPtr<ui::NumericEntryBox>& box,
                             double value) noexcept;
    // 콤보의 index번 항목을 모은다(값에 맞춘 고름이면 아무 일도 없다).
    void CommitSettingChoice(uint32 target, usize row, int32 index) noexcept;
    void CommitLodCount(const WeakPtr<ui::NumericEntryBox>& box, double value) noexcept;
    // 이 화면이 방금 슬롯에 한 일이다. 모은 높이 그림은 슬롯 번호로 짝지으므로, 모르는 까닭으로
    // 슬롯 수가 바뀌면 버린다.
    struct SlotEdit {
        // 슬롯을 끝에 더했거나 removed를 지웠다.
        bool known = false;
        Optional<uint32> removed{};
    };
    // before에서 next로 바뀌어 어긋난 모은 값을 버린다(9.6절 5·18.5절 2). 지운 슬롯이 있으면
    // before의 높이 그림도 맞춘다.
    void DropStaleSettings(Shape& before, const Shape& next, const SlotEdit& slots) noexcept;
    // 메시를 다시 읽어 모은 값, 행, 칸을 맞춘다.
    void ReadMesh(const SlotEdit& slots) noexcept;
    // 지운 슬롯의 높이 그림을 모은 목록과 앞 모양의 목록 stored에서 지운다.
    void DropRemovedSlot(uint32 slot, Array<DisplacementEntry>& stored) noexcept;
    // LOD 머리의 글이다(보일 수가 없으면 빈 글).
    Text HeaderTrianglesText(uint32 lod) const noexcept;
    Text HeaderVerticesText(uint32 lod) const noexcept;
    void SyncHeaders() noexcept;

    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;
    void OnTransactionEvent(const TransactionEvent& event) noexcept override;
    // 닫히는 Transaction이 LOD 설정 에셋이나 메시를 바꿨으면 에셋의 값을 메시로 옮긴다. 같은
    // Transaction에 기록되므로 실행 취소가 둘을 함께 되돌린다.
    void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override;

    // 지금 모양을 out에 구한다(사용 표 — 원본 LOD마다 ResolveSectionSlots). resolved가 있으면
    // LOD마다 섹션 슬롯도 남긴다(지우기 번호 고침).
    Result<void> ReadShape(Shape& out, Array<Array<SectionSlot>>* resolved) noexcept;
    // 원본 정체를 구한다.
    Result<SourceKey> KeyOf(const MeshSourceData& data) const noexcept;
    // 원본 LOD lod의 묶음 슬롯 이름을 기억에서 주거나(정체가 같으면) 원본을 열어 읽는다. 원본을
    // 읽지 못하면 Warning 뒤 readable이 거짓인 항목이다(오류는 할당 실패·준비 안 됨뿐이다).
    Result<const LodNames*> GroupNames(uint32 lod, const MeshSourceData& data) noexcept;
    // 지금 값으로 살아 있는 요소를 맞춘다(슬롯 행·섹션 행).
    void SyncWidgets() noexcept;
    void SyncSlots() noexcept;
    void SyncSection(uint32 lod, uint32 section) noexcept;
    // 이름 칸 box의 확정이다. box가 슬롯의 살아 있는 칸이 아니면(다시 지어 번호가 다른 슬롯일 수
    // 있다) 쓰지 않는다.
    void CommitSlotName(uint32 slot, const WeakPtr<ui::EditableTextBox>& box,
                        StringView text) noexcept;
    // 지우기 경고의 답이다(revision은 물을 때 문서 revision).
    void AnswerDelete(uint32 slot, uint64 revision, bool accepted) noexcept;
    // 지금 상태를 다시 읽어 지울 수 있으면 지운다.
    void RemoveSlot(uint32 slot) noexcept;

    // ---- 텍스처 메뉴(MeshDetailsTextures.cpp — 8.7.1절) ----

    // 머티리얼이 쓰는 텍스처 하나다.
    struct UsedTexture {
        explicit UsedTexture(Allocator& allocator) noexcept : name(allocator) {
        }

        AssetId id{};
        String name;
    };

    // material이 쓰는 텍스처를 out에 이름 순으로 채운다(번역 한 번 — 머티리얼이 없으면 빈다).
    // 모으며 연 패키지는 닫지 않는다(8.7.1절 4). 오류: 에셋 문맥 없음 NotReady,
    // 카탈로그·모으기·이름 읽기 오류.
    Result<void> ReadUsedTextures(ObjectHandle material, Array<UsedTexture>& out) noexcept;
    Result<void> AddUsedTexture(ObjectHandle texture, Array<UsedTexture>& out) noexcept;
    // 단추의 켜짐을 지금 머티리얼에 맞추고 툴팁 글을 준다(모으지 못하면 Warning 뒤 켜 둔다).
    Text RefreshTextures(uint32 slot, ui::ComboButton& combo) noexcept;
    // 머티리얼이 바뀐 slot 단추를 다음 프레임에 맞춘다(그때까지는 머티리얼이 있으면 켜 둔다).
    void DeferTextures(uint32 slot, const SharedPtr<ui::ComboButton>& combo) noexcept;
    void RunDeferredTextures(uint32 slot) noexcept;
    Text TexturesToolTip(ObjectHandle material, const Result<void>& read, bool any) const noexcept;
    Result<SharedPtr<ui::ComboButton>> MakeTexturesCombo(Allocator& allocator,
                                                         uint32 slot) noexcept;
    Result<SharedPtr<ui::Element>> MakeTexturesMenu(ui::ComboButton& combo, uint32 slot) noexcept;
    // 텍스처를 Asset Browser에서 보인다(실패는 Warning).
    void BrowseTexture(AssetId texture) noexcept;

    // 행 공장이다(MeshDetailsSlots.cpp).
    Result<void> AddRows(InspectorLayoutBuilder& layout) noexcept;
    Result<SharedPtr<ui::Element>> MakeHeaderValue(Allocator& allocator,
                                                   const InspectorRowUi& ui) noexcept;
    Result<SharedPtr<ui::Element>> MakeSlotValue(Allocator& allocator, const InspectorRowUi& ui,
                                                 uint32 slot) noexcept;
    Result<SharedPtr<ui::Element>> MakeNoMaterials(Allocator& allocator,
                                                   const InspectorRowUi& ui) noexcept;

    // ---- 강조·격리(MeshDetailsMarks.cpp — 13.5절 2) ----

    // 이름 줄 아래에 Highlight·Isolate 체크를 더하고 widgets에 적는다.
    Result<void> AddMarkChecks(Allocator& allocator, ui::StackPanel& column,
                               const MarkTarget& target, MarkWidgets& widgets) noexcept;
    // 슬롯 행의 이름 칸이다(name과 체크 둘).
    Result<SharedPtr<ui::Element>> MakeSlotName(Allocator& allocator, uint32 slot,
                                                const Text& name) noexcept;
    // 미리보기가 그릴 수 있는 대상인지다(Minimum LOD 아래 LOD의 섹션이면 체크가 꺼진다).
    bool CanMark(const MarkTarget& target) const noexcept;
    bool IsMarked(const MarkTarget& target, bool isolate) const noexcept;
    void SetMarked(const MarkTarget& target, bool isolate, bool on) noexcept;
    // 살아 있는 체크를 창 상태에 맞춘다.
    void SyncMarks() noexcept;
    // 지금 모양에 없는 섹션·슬롯의 강조·격리를 지운다.
    Result<void> DropMissingMarks() noexcept;

    // LOD 범주·섹션 행 공장이다(MeshDetailsSections.cpp — 8.6절 1–4).
    // rowsLeft는 이 짓기에 더 넣을 수 있는 사용자 정의 행 수다(쓴 만큼 줄인다). reserved는 뒤에 올
    // LOD들의 최소 행 수다. 섹션이 남은 자리보다 많으면 섹션 행 대신 알림 행 하나와 Warning이다
    // (배치 전체가 실패하지 않는다 — 8.6절 8).
    Result<void> AddLodCategory(InspectorLayoutBuilder& layout, uint32 lod, usize reserved,
                                usize& rowsLeft) noexcept;
    Result<void> AddSectionRows(InspectorLayoutBuilder& layout, StringView category, uint32 lod,
                                bool tooMany) noexcept;
    // 섹션 행의 검색 글이다(머티리얼 에셋 이름 — UE와 같다, 없으면 행 이름).
    Text SectionFilterText(uint32 lod, uint32 section) const noexcept;
    Result<SharedPtr<ui::Element>> MakeLodHeader(Allocator& allocator, uint32 lod) noexcept;
    // 섹션 행 자리의 가운데 글 한 줄이다(섹션 없음·너무 많음).
    Result<SharedPtr<ui::Element>> MakeSectionNote(Allocator& allocator, const Text& text) noexcept;
    Result<SharedPtr<ui::Element>> MakeSectionName(Allocator& allocator, uint32 lod,
                                                   uint32 section) noexcept;
    Result<SharedPtr<ui::Element>> MakeSectionValue(Allocator& allocator, uint32 lod,
                                                    uint32 section) noexcept;
    // 섹션 체크 하나다(글은 상자 오른쪽).
    Result<SharedPtr<ui::CheckBox>> MakeSectionFlag(Allocator& allocator, uint32 lod,
                                                    uint32 section, SectionFlag flag,
                                                    const Text& label) noexcept;
    Result<SharedPtr<ui::Element>> MakeSectionSlotMenu(ui::ComboButton& combo, uint32 lod,
                                                       uint32 section) noexcept;
    Result<SharedPtr<ui::Element>> MakeRecomputeMenu(ui::ComboButton& combo, uint32 lod,
                                                     uint32 section) noexcept;

    // ---- 천(MeshDetailsCloth.cpp — 12.4절) ----

    // 천의 글이다: "{이름} - LOD{번호}", NoCloth나 없는 천이면 "None".
    Text ClothText(uint32 cloth, uint32 clothLod) const noexcept;
    // 섹션의 Clothing 콤보다(widgets에 살아 있는 요소를 적는다).
    Result<SharedPtr<ui::ComboButton>> MakeSectionClothCombo(Allocator& allocator, uint32 lod,
                                                             uint32 section) noexcept;
    Result<SharedPtr<ui::Element>> MakeSectionClothMenu(ui::ComboButton& combo, uint32 lod,
                                                        uint32 section) noexcept;
    // 메뉴 항목을 골랐다. 메뉴를 만든 뒤 문서가 바뀌었으면(revision) Warning 뒤 아무 일도 하지
    // 않는다 — 천 번호가 다른 천일 수 있다.
    void PickSectionCloth(uint64 revision, uint32 lod, uint32 section, uint32 cloth,
                          uint32 clothLod) noexcept;
    // Clothing 범주에 천마다 묶음 하나를 더한다(천이 없으면 아무것도 하지 않는다). 자리가 모자라면
    // Warning과 알림 행이다.
    Result<void> AddClothing(InspectorLayoutBuilder& layout, usize& rowsLeft) noexcept;
    Result<SharedPtr<ui::Element>> MakeClothHeader(Allocator& allocator, uint32 cloth) noexcept;
    Result<SharedPtr<ui::Element>> MakeClothStats(Allocator& allocator, uint32 cloth) noexcept;

    // LOD Picker 범주·LOD 설정 행 공장이다(MeshDetailsLods.cpp — 8.7절). 행 자리가 모자라면 LOD
    // Picker는 Warning 뒤 빠진다.
    Result<void> AddLodPicker(InspectorLayoutBuilder& layout, usize& rowsLeft) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodCombo(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodMenu(ui::ComboButton& combo) noexcept;
    // 글 없는 체크다(toolTip이 비면 툴팁 없음).
    Result<SharedPtr<ui::Element>>
    MakeLodCheck(Allocator& allocator, bool checked, const Text& toolTip,
                 Delegate<void(ui::CheckState)>&& onChanged) noexcept;
    // 섹션 묶음 뒤의 설정 행이다: 스킨 메시는 LOD Info 묶음·축소·빌드·LOD 단추, 정적 메시는 Screen
    // Size, LOD 1부터 Source Import Filename, 빌드 묶음, 축소 묶음, LOD 1부터 Remove LOD다.
    Result<void> AddLodSettings(InspectorLayoutBuilder& layout, StringView category,
                                uint32 lod) noexcept;
    // AddLodSettings가 쓰는 행 수다.
    usize LodSettingRows(uint32 lod) const noexcept;
    // LOD Settings 범주의 이름이다(정적·스킨 공용).
    static constexpr StringView LodSettingsCategory = "LOD Settings";
    // LOD Settings 범주를 연다(없으면 만든다).
    static Result<void> EditLodSettingsCategory(InspectorLayoutBuilder& layout,
                                                InspectorCategoryPriority priority) noexcept;
    // LOD Settings 범주다(정적 메시 — 9.4절). 행 자리가 모자라면 Warning 뒤 기본 필드 행이 남는다.
    Result<void> AddLodSettingsCategory(InspectorLayoutBuilder& layout, usize& rowsLeft) noexcept;
    // LOD lod의 Build Settings 묶음이다(정적 메시 — 9.5절).
    Result<void> AddBuildGroup(InspectorLayoutBuilder& layout, StringView category,
                               uint32 lod) noexcept;
    // Number of LODs 행이다.
    InspectorCustomRow MakeLodCountRow() noexcept;

    // ---- LOD 그룹(MeshDetailsLodGroup.cpp — MeshAnimationAssets 5.8.4절) ----

    InspectorCustomRow MakeLodGroupRow() noexcept;
    Result<SharedPtr<ui::Element>> MakeLodGroupCombo(Allocator& allocator) noexcept;
    // 호스트 프로파일이다. 읽지 못했거나 읽는 함수가 없으면 null이다.
    const TargetProfile* HostProfile() noexcept;
    // 메시의 그룹 이름을 out에 쓴다(None은 빈 글).
    Result<void> ReadLodGroup(String& out) const noexcept;
    // 콤보의 항목이다: None(빈 글)과 이름 차례의 그룹. options는 프로파일과 current를 가리킨다.
    Result<void> ListLodGroups(StringView current, Array<StringView>& options) noexcept;
    static int32 IndexOfLodGroup(Span<const StringView> options, StringView name) noexcept;
    // 살아 있는 콤보를 메시의 그룹에 맞춘다.
    void SyncLodGroup() noexcept;
    // 테이블의 그룹이다. 없으면 action의 Warning 뒤 null이다.
    const MeshLodGroup* FindLodGroup(Name name, StringView action) noexcept;
    // 물음을 연다. 열지 못했거나 다른 물음이 열려 있으면 거짓이고 reply는 불리지 않는다.
    bool AskLodGroup(const SharedPtr<ui::Element>& from, ui::AppMessageType type, Text&& message,
                     ConfirmReply&& reply, StringView action) noexcept;
    void AnswerLodGroup(uint64 revision, bool accepted) noexcept;
    // 그룹을 쓴다(실행 취소 하나). None이면 이름만 쓴다.
    bool WriteLodGroup(Name name) noexcept;
    // 그룹이 만드는 LOD를 임포트로 바꾸려는 것이면 그룹을 뗄지 묻고 참이다. 거짓이면 물을 것이
    // 없으니 바로 임포트한다.
    bool AskImportOverLodGroup(uint32 generation, uint32 lod, MeshLodImportMode mode) noexcept;
    void AnswerImportOverLodGroup(uint32 generation, uint32 lod, MeshLodImportMode mode,
                                  uint64 revision, bool accepted) noexcept;
    // Apply Changes 단추의 자리다.
    enum class ApplyPlace : uint8 {
        LodSettings,
        Build,
        Reduction,
        Polyte,
    };
    // Apply Changes 행이다(lod는 Build·Reduction만 본다).
    InspectorCustomRow MakeApplyRow(ApplyPlace place, uint32 lod) noexcept;
    // 이름 칸을 비우고 값 칸에 단추를 두는 행이다(UE — 단추에 글이 있다). 행 이름은 검색과
    // 접근성이 쓴다. enabled는 부르는 쪽이 정한다.
    static InspectorCustomRow MakeButtonRow(StringView tag, Text&& name) noexcept;
    // 글 단추를 왼쪽에 놓은 칸이다. 격자가 맨 위 요소의 켜짐을 덮으므로 단추는 안에 둔다.
    struct ButtonCell {
        SharedPtr<ui::Element> holder;
        SharedPtr<ui::Button> button;
    };
    Result<ButtonCell> MakeButtonCell(Allocator& allocator, const Text& label,
                                      Delegate<void()>&& onClicked) noexcept;
    // Remove LOD 행이다(LOD 1부터).
    InspectorCustomRow MakeRemoveLodRow(uint32 lod) noexcept;
    Result<SharedPtr<ui::Element>> MakeRemoveLodCell(Allocator& allocator, uint32 lod) noexcept;
    // LOD에서 지울 것이다.
    enum class LodRemoval : uint8 {
        Lod,
        // 스킨 메시 LOD가 가진 형상이다(LOD는 남는다).
        Geometry,
    };
    // 지우기 단추 칸이다. 만든 단추를 buildWidgets_에 적는다.
    Result<ButtonCell> MakeRemovalButton(Allocator& allocator, LodRemoval what, uint32 lod,
                                         const TextLiteral& label,
                                         const TextLiteral* toolTip) noexcept;
    // what의 살아 있는 단추 자리다(계약: lod < buildWidgets_.Size()).
    WeakPtr<ui::Button>& RemovalButton(LodRemoval what, uint32 lod) noexcept;
    // 단추 pressed를 눌렀다. 살아 있는 단추가 아니면(다시 짓기 전 — 번호가 다른 LOD일 수 있다)
    // 묻지 않는다.
    void PressRemoval(LodRemoval what, uint32 lod, const ui::Button* pressed) noexcept;
    void AskRemoval(LodRemoval what, uint32 lod) noexcept;
    void AnswerRemoval(LodRemoval what, uint32 lod, uint64 revision, bool accepted) noexcept;

    // ---- 스킨 메시의 LOD(MeshDetailsSkeletalLods.cpp — 19.5·19.6절) ----

    // 원본 LOD마다의 묶음 이름이다. 읽지 못한 원본은 비어 있다.
    struct StoredGroupNames;
    // 메시의 모든 원본·baked 원본의 묶음 이름을 읽는다(원본 열기는 Borrow 밖이어야 하므로 쓰기
    // 전에 부른다). 이미 기억한 원본은 다시 열지 않는다. 오류: 할당 실패, 준비 안 됨.
    Result<void> ReadStoredGroupNames(StoredGroupNames& out) noexcept;
    // 원본 data를 열어 묶음 이름을 out에 적는다. 오류: 원본 읽기·할당의 오류.
    Result<void> LoadGroupNames(const MeshSourceData& data, Array<String>& out) noexcept;
    // 스킨 메시의 LOD를 write로 고친다(실행 취소 하나). 떨어진 천은 Warning으로 남긴다. 실패하면
    // Warning 뒤 거짓이다.
    using SkeletalLodWrite =
        Delegate<Result<bool>(SkeletalMesh& mesh, Span<const SkeletalLodGroupNames> groups,
                              Array<LostClothBinding>& lost)>;
    // extraFields는 sourceLods·sectionInfo·clothing 말고 write가 더 고치는 필드다.
    bool EditSkeletalLods(StringView title, const SkeletalLodWrite& write,
                          Span<const StringView> extraFields = {}) noexcept;
    // 스킨 메시의 ApplyChanges다.
    bool ApplySkeletalChanges() noexcept;
    // 모은 LOD 설정을 쓴 뒤에 모두 지운다(Polyte 설정은 남긴다).
    void ClearStagedLods() noexcept;
    // 모은 Polyte 설정과 높이 그림을 지운다.
    void ClearStagedPolyte() noexcept;
    // LOD Settings 범주에 LOD Import, Number of LODs, Apply Changes, LOD Settings, Minimum LOD 행을
    // 더한다. 행 자리가 모자라면 Warning 뒤 빠진다.
    Result<void> AddSkeletalLodSettings(InspectorLayoutBuilder& layout, usize& rowsLeft) noexcept;
    // LOD 범주 끝의 단추 행이 있는지다.
    bool HasLodButtons(uint32 lod) const noexcept;
    // Apply Changes, Remove this LOD, Remove Geometry, Reimport, Reimport (New File) 단추의 행이다.
    InspectorCustomRow MakeLodButtonsRow(uint32 lod) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodButtonsCell(Allocator& allocator, uint32 lod) noexcept;

    // ---- LOD 설정 에셋(MeshDetailsLodSettings.cpp — MeshAnimationAssets 6.9절) ----

    // 두 필드의 기본 행을 숨긴다.
    Result<void> HideLodSettingsFields(InspectorLayoutBuilder& layout) noexcept;
    // LOD Settings·Minimum LOD 행을 더한다.
    Result<void> AddLodSettingsAssetRows(InspectorLayoutBuilder& layout) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodSettingsAssetCell(Allocator& allocator) noexcept;
    // 에셋의 값을 옮기는 방법이다. Recorded는 닫히는 Transaction에 기록하고, Unrecorded는 dirty로만
    // 둔다.
    enum class FollowWrite : uint8 {
        Recorded,
        Unrecorded,
    };

    // 기록으로 맞추지 못한 값을 기록 없이 옮긴다. 창을 열 때와 기록이 바뀔 때마다 불린다. 편집은
    // OnTransactionClosing이 이미 맞췄으므로 보통은 창을 열 때 낡은 값만 쓴다.
    void FollowLodSettings() noexcept;
    // 메시의 값이 에셋과 다르면 옮긴다. 실패하면 메시는 전의 값이다.
    Result<void> CopyFromLodSettings(ObjectHandle asset, FollowWrite how) noexcept;
    // 옮기지 못한 까닭을 로그에 남긴다. 같은 까닭이 이어지면 한 번만이다. Busy는 다른 편집이 열려
    // 있는 것이고 그 편집이 끝나면 다시 옮기므로 남기지 않는다.
    void ReportFollowError(ErrorCode error) noexcept;
    // 에셋이 정하는 LOD의 수다. 메시의 LOD 수보다 클 수 있다.
    usize LockedLods() const noexcept;
    // 잠긴 LOD의 수가 바뀌었으면 그 LOD에 모아 둔 축소 설정을 버리고 행을 다시 짓는다.
    void SyncLockedLods() noexcept;
    // 새 에셋의 처음 폴더와 이름이다.
    Result<void> SuggestLodSettingsPath(String& folder, String& name) const noexcept;
    void CreateLodSettings(StringView path) noexcept;
    // 에셋을 만들지 못한 까닭을 로그와 알림으로 남긴다.
    void ReportLodSettingsFailure(Text&& notice, StringView path, ErrorCode error) noexcept;

    // ---- LOD 임포트 행(MeshDetailsLodImport.cpp — 10.14절 6) ----

    // 지금 LOD를 가져올 수 있는지다(행의 켜짐).
    bool CanImportLods() const noexcept;
    // 메뉴·단추가 부른다. generation이 지금 행 구성이 아니면 아무것도 하지 않는다.
    void ImportLod(uint32 generation, uint32 lod, MeshLodImportMode mode) noexcept;
    void StartLodImport(uint32 lod, MeshLodImportMode mode) noexcept;
    InspectorCustomRow MakeLodImportRow() noexcept;
    Result<SharedPtr<ui::Element>> MakeLodImportCombo(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodImportMenu(ui::ComboButton& combo) noexcept;
    // 정적 메시 LOD의 Source Import Filename 행이다.
    InspectorCustomRow MakeSourceFileRow(uint32 lod) noexcept;
    Result<SharedPtr<ui::Element>> MakeSourceFileCell(Allocator& allocator, uint32 lod) noexcept;
    // LOD lod에 기록된 파일이다(읽지 못하면 Warning 뒤 빈 글).
    String ReadSourceFile(uint32 lod) const noexcept;
    // 파일 이름 칸 box의 확정이다. 쓰지 못하면 칸을 기록된 값으로 돌린다.
    void CommitSourceFile(uint32 generation, uint32 lod, const WeakPtr<ui::EditableTextBox>& box,
                          StringView text) noexcept;
    // 스킨 메시 LOD의 Reimport·Reimport (New File) 단추를 line에 더한다.
    Result<void> AddReimportButtons(Allocator& allocator, ui::WrapStack& line, uint32 lod) noexcept;

    // 메시가 Polyte로 그려지는지다(지금 메시 값 — 읽지 못하면 Warning 뒤 거짓).
    bool UsesPolyte() const noexcept;
    Result<SharedPtr<ui::Element>> MakeBuildCell(Allocator& allocator, uint32 lod,
                                                 usize row) noexcept;
    Result<SharedPtr<ui::Element>> MakeBuildNumber(Allocator& allocator, uint32 lod,
                                                   usize row) noexcept;
    Result<SharedPtr<ui::Element>> MakeBuildScale(Allocator& allocator, uint32 lod) noexcept;
    Result<SharedPtr<ui::Element>> MakeLodCountBox(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeAutoScreenSizeCheck(Allocator& allocator) noexcept;
    Result<SharedPtr<ui::Element>> MakeApplyCell(Allocator& allocator, ApplyPlace place,
                                                 uint32 lod) noexcept;
    // 숫자·벡터 칸의 확정이다. box가 살아 있는 칸이 아니면(다시 짓기 전의 칸) 모으지 않는다.
    void CommitBuildNumber(uint32 lod, usize row, const WeakPtr<ui::NumericEntryBox>& box,
                           double value) noexcept;
    void CommitBuildScale(uint32 lod, const WeakPtr<ui::VectorInputBox>& box, uint32 axis,
                          double value) noexcept;
    // LOD Settings·빌드 묶음의 살아 있는 요소를 지금 값에 맞춘다.
    void SyncLodSettings() noexcept;
    void SyncBuild(uint32 lod) noexcept;
    // 살아 있는 Apply Changes 단추를 모두 켜거나 끈다.
    void SyncApplyButtons() noexcept;

    // 고른 LOD가 없어졌으면 AutoLod로 돌리고, 없어진 섹션·슬롯의 강조·격리를 지운다(shape_를 바꾼
    // 뒤 부른다). 오류: 할당 실패.
    Result<void> DropMissing() noexcept;
    // 미리보기 값이 바뀌었다(이 배치·viewport 툴바·다른 쓰는 쪽) — 보이는 LOD를 다시 짓는다.
    void OnPreviewChanged() noexcept;

    // 섹션의 살아 있는 요소 자리다(없으면 null).
    SectionWidgets* FindSectionWidgets(uint32 lod, uint32 section) noexcept;
    // Material Slot 콤보 글·툴팁이다(툴팁은 없으면 빈 Text).
    Text SectionSlotText(const SectionState& state) const noexcept;
    Text SectionSlotToolTip(uint32 lod, const SectionState& state) const noexcept;
    // 슬롯 이름이다(None·없는 슬롯은 "None").
    Text SlotNameText(uint32 slot) const noexcept;
    // Generate Up To 숫자 칸 box의 확정이다(살아 있는 칸이 아니거나 값이 꺼졌으면 쓰지 않는다).
    void CommitGenerateUpTo(uint32 lod, uint32 section, const WeakPtr<ui::NumericEntryBox>& box,
                            double value) noexcept;
    // 섹션 정보 하나를 change로 고쳐 쓴다(8.6절 5 — 없던 항목은 LOD 0 사본에서 시작한다).
    using SectionChange = Delegate<void(MeshSectionInfo&)>;
    void EditSection(uint32 lod, uint32 section, StringView title,
                     const SectionChange& change) noexcept;
    // 섹션 하나의 JSON 객체를 쓴다.
    Result<void> WriteSectionJson(JsonWriter& writer, const SectionState& state) const noexcept;
    // 클립보드 글의 섹션 하나다. info는 지금 값에 있는 키만 덮은 값이고(materialIndex는 쓰지
    // 않는다), slot은 쓸 슬롯이다(UnknownSlot이면 쓰지 않는다).
    struct PastedSection {
        uint32 section = 0;
        uint32 slot = UnknownSlot;
        // 아는 키가 하나라도 있었는지다.
        bool known = false;
        MeshSectionInfo info{};
    };
    Result<void> ReadPastedSection(JsonValue value, uint32 lod, PastedSection& out) noexcept;
    void ApplyPastedSections(uint32 lod, Span<const PastedSection> pasted,
                             StringView title) noexcept;
    // 클립보드 글을 읽어 parse(뿌리 객체)를 부른다. 실패는 Warning이다.
    void PasteJson(StringView action, const Delegate<Result<void>(JsonValue root)>& parse) noexcept;

    // 슬롯의 지금 머티리얼·덧씌움이다(에셋 칸이 읽는다 — 없는 슬롯은 빈 값).
    struct Materials {
        ObjectHandle material{};
        ObjectHandle overlay{};
    };
    Materials SlotMaterials(uint32 slot) const noexcept;

    // 메시 값을 읽는다(읽기 Borrow 동안 fn(view) — 실패는 그 오류).
    Result<bool> VisitMesh(bool write, const MeshVisitor& visit) const noexcept;
    // clip이 이 메시와 같은 스켈레톤을 쓰는지다. 메시에 스켈레톤이 없으면 거짓이다.
    bool SharesSkeleton(AssetId clip) const noexcept;
    // 섹션 값을 읽을 LOD가 메시에 있는지다. 메시를 읽지 못해 옛 모양이 남았으면 거짓일 수 있다.
    static bool HasSectionLod(const MeshView& view, uint32 lod) noexcept;
    // 섹션 값 편집의 시작 값이다(앞 LOD를 줄인 LOD는 이어받은 값 — 18.6절 1·19.7절).
    static MeshSectionInfo ReadSectionInfo(const MeshView& view, uint32 lod,
                                           uint32 section) noexcept;
    // 섹션 정보 하나를 info로 쓴다(바꿨으면 참). 스킨 메시 LOD 0이면 항목이 없어 그 값으로 보이던
    // 다른 LOD는 지금 값을 항목으로 남긴다(UE 스킨 메시는 섹션 값이 LOD마다 따로다 — 8.6절 5).
    // LOD 0을 줄여 만들며 이어받는 LOD는 함께 바뀐다(19.7절 2).
    Result<bool> WriteSectionInfo(const MeshView& view, uint32 lod, uint32 section,
                                  const MeshSectionInfo& info) const noexcept;
    // 섹션 슬롯을 쓴다(SetSectionSlot 규칙 — 바꿨으면 참).
    static Result<bool> WriteSectionSlot(const MeshView& view, uint32 lod, uint32 section,
                                         uint32 slot, uint32 defaultSlot) noexcept;
    // EditFields 한 번이다(fields는 도구 이름 — 8.3절 6). apply는 쓰기 Borrow 안에서 불린다
    // (바꿨으면 참). 명령이 성공했으면 참이다(바꾼 것이 없어도).
    bool Edit(Span<const StringView> fields, StringView title, const MeshVisitor& apply) noexcept;
    // 종류별 UE 제목이다.
    StringView Title(StringView skeletal, StringView staticMesh) const noexcept;
    void AnswerClose(ui::AppReturnType answer) noexcept;
    // 슬롯 하나의 JSON 객체를 쓴다.
    Result<void> WriteSlotJson(JsonWriter& writer, const MeshMaterialSlot& slot) noexcept;
    // 클립보드 글의 슬롯 하나(JSON 객체)에서 머티리얼·덧씌움을 읽는다(키가 없으면 has가 거짓).
    struct PastedSlot {
        bool hasMaterial = false;
        bool hasOverlay = false;
        ObjectHandle material{};
        ObjectHandle overlay{};
    };
    Result<void> ReadPastedSlot(JsonValue value, PastedSlot& out) noexcept;
    // 붙여넣기 쓰기(앞에서부터 slots 수만큼).
    void ApplyPasted(Span<const PastedSlot> slots, uint32 first, StringView title) noexcept;
    void Warn(StringView action, ErrorCode error) const noexcept;

    Allocator& allocator_;
    MeshEditorKind kind_ = MeshEditorKind::Static;
    EditDocument* document_ = nullptr;
    ObjectHandle mesh_{};
    MeshEditTarget target_;
    MeshEditorExtensions* extensions_ = nullptr;
    bool started_ = false;
    bool reductionAvailable_ = false;
    MeshLodImport* lodImport_ = nullptr;
    AssetEditorWindow* window_ = nullptr;
    // 행 구성의 판이다. 다시 짓거나 다시 짓기를 요청할 때 오른다 — 앞 판의 메뉴·단추·칸은 LOD
    // 번호가 어긋날 수 있어 쓰지 않는다.
    uint32 rowGeneration_ = 0;
    InspectorAssetContext assets_{};
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shape shape_;
    Array<LodNames> lodNames_;
    Array<SlotWidgets> slotWidgets_;
    // LOD마다 섹션 행 요소다(Customize가 모양대로 잡는다).
    Array<Array<SectionWidgets>> sectionWidgets_;
    // LOD마다 빌드 묶음 요소다(Customize가 모양대로 잡는다).
    Array<BuildWidgets> buildWidgets_;
    WeakPtr<ui::Button> applyButton_;
    WeakPtr<ui::CheckBox> autoScreenSizeCheck_;
    WeakPtr<ui::TextComboBox> lodGroupCombo_;
    WeakPtr<ui::ComboButton> lodImportCombo_;
    WeakPtr<ui::NumericEntryBox> lodCountBox_;
    WeakPtr<InspectorObjectEntryBox> lodSettingsBox_;
    WeakPtr<ui::Button> generateLodSettingsButton_;
    // LOD마다 축소 묶음 요소다(Customize가 모양대로 잡는다).
    Array<SettingWidgets> reductionWidgets_;
    SettingWidgets polyteWidgets_{};
    DisplacementListWidgets displacementWidgets_;
    Array<HeaderWidgets> headerWidgets_;
    // 모은 빌드 설정이다(LOD마다 많아야 하나, 순서 없음).
    Array<StagedBuild> stagedBuilds_;
    // 모은 축소·Polyte 설정이다(target마다 많아야 하나, 순서 없음).
    Array<StagedSettings> stagedSettings_;
    Optional<StagedCount> stagedLodCount_;
    // 모은 높이 그림이다. displacementStaged_가 참일 때만 쓴다(빈 목록도 모은 값이다).
    Array<DisplacementEntry> stagedDisplacement_;
    bool displacementStaged_ = false;
    // Number of LODs 칸에 마지막으로 맞춘 수다.
    uint32 shownLodCount_ = 0;
    // 미리보기가 그리는 쿠킹 결과다(SetBuiltLods).
    Array<BuiltLod> builtLods_;
    BuiltLodsCurrent builtLodsCurrent_{};
    // 이 화면이 쓰는 동안 참이다. 그동안 오는 문서 알림은 다 쓴 뒤에 한 번에 처리한다. 쓰다
    // 실패하면 반쯤 쓴 메시의 알림이 먼저 오므로, 그때 읽으면 되돌아올 값과 견줘 모은 값을 잃는다.
    bool writing_ = false;
    // 쓰는 동안 화면을 다시 지었으면 쓰기 전의 모양이다. 다 쓴 뒤 모은 값을 이것과 견준다.
    Optional<Shape> beforeWrite_;
    // 고른 LOD를 가진 창의 미리보기 값이다.
    MeshPreviewState* preview_ = nullptr;
    DelegateHandle previewChanged_{};
    // 마지막 짓기가 본 미리보기 LOD다(이것이 달라질 때만 다시 짓는다).
    int32 shownPreviewLod_ = AutoLod;
    // DropMissing이 값을 되돌리는 동안이다(모양을 이미 바꿨으므로 다시 짓기를 청하지 않는다).
    bool droppingMissing_ = false;
    bool customLods_ = false;
    // Custom에서 끈 LOD다(번호 차례 — 크기 밖은 켜짐).
    Array<bool> lodUnchecked_;
    ConfirmHook confirmDelete_{};
    CloseHook closeHook_{};
    RemoveLodHook removeLodHook_{};
    LodGroupHook lodGroupHook_{};
    LodSettingsPathHook lodSettingsPathHook_{};
    ProfileReader profileReader_{};
    // 읽은 호스트 프로파일이다. 읽기는 한 번만 해 본다.
    UniquePtr<TargetProfile> profile_;
    bool profileAsked_ = false;
    // 메시에 에셋의 값을 옮기는 동안이다(그 쓰기의 통지가 다시 부르지 않게 한다).
    bool followingLodSettings_ = false;
    // 마지막으로 옮기지 못한 까닭이다(같은 까닭의 Warning을 되풀이하지 않는다).
    ErrorCode followError_ = ErrorCode::None;
    // 지금 행이 잠근 LOD 수다.
    usize shownLockedLods_ = 0;
    // 바꾸기를 묻고 있는 그룹이다.
    Name askedLodGroup_;
    // 닫기 물음이 열린 동안 답할 곳이다.
    CloseReply closeReply_{};
    // 열린 물음이다(슬롯·LOD 지우기와 닫기 — 답할 때까지 쥔다).
    SharedPtr<ui::MessageDialog> dialog_;
    bool deleteWarningConsumed_ = false;
    uint32 sourceLoads_ = 0;
    // 텍스처 모으기의 노드 카탈로그다(처음 쓸 때 만든다).
    UniquePtr<MaterialCookCatalog> catalog_;
};

} // namespace rocks::editor
