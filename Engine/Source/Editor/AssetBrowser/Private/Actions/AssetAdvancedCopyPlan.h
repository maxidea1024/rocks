#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace rocks {
class AssetIndex;
} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;
struct AssetOperationReport;
struct AssetCopyRequest;

// 부모가 없는 행(맨 위 행)의 부모 번호다.
inline constexpr uint32 AssetAdvancedCopyNoParent = NumericLimits<uint32>::Max();

// Advanced Copy 계획의 행 하나다(에셋 하나 — Docs/Design/RocksStrata 36.3절 23).
struct AssetAdvancedCopyRow {
    explicit AssetAdvancedCopyRow(Allocator& allocator) noexcept
        : source(allocator), relative(allocator), children(allocator) {
    }

    AssetAdvancedCopyRow(AssetAdvancedCopyRow&&) noexcept = default;
    AssetAdvancedCopyRow& operator=(AssetAdvancedCopyRow&&) noexcept = default;

    AssetId id{};
    // 원본 논리 경로다(색인 철자 — "/Game/Props/Tex/T").
    String source;
    // 대상 폴더 아래 상대 대상이다(디렉터리 + 이름 — "Tex/T", 바로 아래면 "T").
    String relative;
    // 부모 행 번호다(맨 위 행은 AssetAdvancedCopyNoParent).
    uint32 parent = AssetAdvancedCopyNoParent;
    // 자식 행 번호다(원본 경로 순 — UE FCompareFAdvancedCopyReportNodeByName).
    Array<uint32> children;
    // 복사할지다(처음엔 맨 위 행만 참 — UE CloneSet).
    bool checked = false;
};

// Asset Browser Advanced Copy Here의 계획이다(Docs/Design/RocksStrata 36장 36.3절 23 — UE
// AssetTools BeginAdvancedCopyPackages·GenerateAdvancedCopyDestinations·
// RecursiveGetDependenciesAdvanced, UAdvancedCopyCustomization 기본 거름). 색인과 입력만 받아 행
// 트리(맨 위 행 = 끈 에셋·끈 폴더 안 에셋, 자식 행 = 처음 찾은 부모 아래 의존)와 행마다 상대 대상을
// 만든다. 보고 대화상자가 이 계획을 보이고 고름·Find/Replace를 받으며, OK면 ResolveRequests로
// 세션 AdvancedCopy 입력을 만든다.
//
// - 거름: 엔진 콘텐츠의 에셋(프로젝트 콘텐츠·프로젝트 플러그인만 행이 된다), 레벨 에셋(LevelAsset),
// 색인에 없는 의존(missing)은 행이 없다(맨 위
//   입력에도 — 걸러진 입력 에셋은 행이 없다). 같은 id·같은 경로가 여럿인 색인 항목도 뺀다(Warning).
// - 같은 에셋은 한 행이다(먼저 만든 행 — 맨 위 행을 모두 만든 뒤 의존을 단다).
// - 뿌리 폴더: 에셋 입력은 에셋 경로 자체, 폴더 입력은 그 부모다. 상대 대상은 행 에셋 디렉터리와
//   그 행을 만든 입력 뿌리의 공통 앞 구성 요소(비교 키)를 뗀 나머지 + 이름이다.
//
// 사용 예(보고 대화상자):
//   AssetAdvancedCopyPlan plan(allocator);
//   const StringView paths[] = {"/Game/Props/Rock"};
//   (void)plan.Build(session.Service().Index(), paths, "/Game/Target", true);
//   plan.SetChecked(plan.Roots()[0], true, true);  // 자손까지
//   String shown(allocator);
//   (void)AssetAdvancedCopyPlan::DirectoryShown(plan.Row(0).relative.View(), shown);  // "."
//
// 수명: 값 객체다(행은 색인을 가리키지 않는다 — Build 뒤 색인이 바뀌어도 행은 그대로다). UI 스레드
// 전용이다.
class AssetAdvancedCopyPlan {
public:
    explicit AssetAdvancedCopyPlan(Allocator& allocator) noexcept;

    AssetAdvancedCopyPlan(const AssetAdvancedCopyPlan&) = delete;
    AssetAdvancedCopyPlan& operator=(const AssetAdvancedCopyPlan&) = delete;

    // paths(에셋·폴더 논리 경로 — 끌어 놓기 Filter를 통과한 순서)를 targetFolder(`/Game` 아래 논리
    // 폴더)로 복사하는 행을 새로 만든다(앞 행은 버린다). generateDependencies면 의존 행을 단다(UE
    // "Generate Dependencies to Copy"). 경로가 색인 에셋이면 에셋 입력, 아니면 폴더 입력(그 아래
    // 에셋 전부 — 색인 경로 순)이다. 행이 없어도 성공이다(대화상자는 "not selected any valid
    // sources" 글).
    //
    // 오류: targetFolder가 `/Game` 또는 그 아래가 아니면 InvalidArgument, 입력 경로가 논리 경로
    // 규칙을 어기면 InvalidArgument(Warning — 그 경로), 색인 조회·할당 실패. 오류면 행이 없다.
    Result<void> Build(const AssetIndex& index, Span<const StringView> paths,
                       StringView targetFolder, bool generateDependencies) noexcept;

    StringView TargetFolder() const noexcept {
        return target_.View();
    }

    bool GeneratesDependencies() const noexcept {
        return dependencies_;
    }

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    // index번째 행이다(index < RowCount — 범위 밖은 계약 위반).
    const AssetAdvancedCopyRow& Row(usize index) const noexcept {
        return rows_[index];
    }

    // 맨 위 행 번호다(입력 순 — 폴더 입력 안은 색인 경로 순).
    Span<const uint32> Roots() const noexcept {
        return roots_.View();
    }

    // row의 고름을 checked로 둔다. recursive면 자손 행도 모두 같은 값이다(UE Shift+고르기 —
    // ApplyWillCopyCheckedState). 범위 밖 row는 Warning과 아무것도 하지 않는다.
    void SetChecked(uint32 row, bool checked, bool recursive) noexcept;
    // 켠 행이 하나라도 있는지다(OK 단추).
    bool HasChecked() const noexcept;

    // relative에서 find를 replace로 모두 바꾼 글을 out에 둔다(ASCII 대소문자 무시, 왼쪽부터 겹치지
    // 않게 — UE FString::Replace 기본). find가 비면 relative 그대로다. 오류: 할당 실패.
    static Result<void> ApplyReplace(StringView relative, StringView find, StringView replace,
                                     String& out) noexcept;
    // Relative Destination 열 글이다: relative의 디렉터리가 있으면 "./<디렉터리>", 없으면 "."이다
    // (UE "." + 잘라낸 대상의 FPaths::GetPath). 오류: 할당 실패.
    static Result<void> DirectoryShown(StringView relative, String& out) noexcept;

    // 켠 행마다(행 번호 순) 원본과 대상(대상 폴더 + "/" + find·replace를 적용한 상대 대상)을
    // sources·targets에 두고(둘 다 먼저 비운다), requests에 그 둘을 가리키는 세션 입력을 둔다
    // (sources·targets가 살아 있는 동안 쓴다). 대상이 차 있거나 앞 행 대상과 비교 키가 같으면 세션
    // FindFreePath의 첫 빈 이름이다(reserved = 앞 행 대상 — 36.6절 36).
    //
    // 오류: 대상이 경로 규칙을 어기면 그 오류(report.path = 그 대상, report.diagnostic
    // InvalidPath), FindFreePath의 오류(report.path = 그 대상), 할당 실패. 켠 행이 없으면
    // InvalidArgument다.
    Result<void> ResolveRequests(EditorAssetSession& session, StringView find, StringView replace,
                                 Array<String>& sources, Array<String>& targets,
                                 Array<AssetCopyRequest>& requests,
                                 AssetOperationReport& report) const noexcept;

private:
    Allocator& allocator_;
    String target_;
    bool dependencies_ = false;
    Array<AssetAdvancedCopyRow> rows_;
    Array<uint32> roots_;
};

} // namespace rocks::editor
