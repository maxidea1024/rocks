#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDependencies.h"
#include "MaterialShaderReport.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialDiagnosticInnerSite.h>
#include <MaterialCompiler/MaterialExpandedSite.h>
#include <MaterialCompiler/MaterialSourceLocation.h>
#include <MaterialCompiler/MaterialTranslationTarget.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class MaterialCookCatalog;
class MaterialTranslationPrepared;

} // namespace rocks

namespace rocks::material {

struct MaterialTranslation;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;
struct GraphNodeTitle;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AppliedAssetReader;
class MaterialAssetTitles;
class MaterialStandIn;

// 번역 결과(IR)에서 센 자원 수다. 셰이더 명령 수가 아니다.
struct MaterialStatistics {
    uint32 textures = 0;
    uint32 samplers = 0;
    // 형식의 샘플러 상한이다.
    uint32 maxSamplers = 0;
    // 정점에서 픽셀로 보내는 scalar 수다(텍스처 좌표와 사용자 보간).
    uint32 interpolants = 0;
    uint32 constantBytes = 0;
    uint32 values = 0;

    friend bool operator==(const MaterialStatistics&, const MaterialStatistics&) noexcept = default;
};

// Update가 바꾼 것이다.
struct MaterialDiagnosisChange {
    bool statistics = false;
    // 진단이나 그 노드 이름이다.
    bool diagnostics = false;
    // 노드에 붙일 진단이다(Marks).
    bool marks = false;
    // 셰이더 수다(ShaderCount).
    bool shaderCount = false;
    // 마지막에 알린 것과 다른 오류가 있다. 고친 뒤 다시 낸 같은 오류는 새 오류지만, 편집하는 동안
    // 다시 컴파일해 돌아온 같은 셰이더 오류는 아니다.
    bool newErrors = false;

    bool IsAny() const noexcept {
        return statistics || diagnostics || marks;
    }
};

// 머티리얼 하나를 쿠킹과 같은 함수로 번역해 진단과 자원 수를 만들고, 그 원문을 셰이더로 컴파일한
// 오류를 더한다(Docs/Design/MaterialEditor 11장 MES1·MES3·MES7·MES13–MES17). 화면을 모른다. 언제
// 부를지는 쓰는 쪽이 정한다(MES2).
//
// 함수(15.6절)는 모든 출력 노드를 하나씩 본 결과를 합친다. 자원 수와 셰이더 원문은 보이는 출력의
// 것이고, 출력을 보고 있지 않으면 첫 출력의 것이다.
//
// 사용 예(문서가 바뀐 다음 프레임):
//   MaterialDiagnosis diagnosis(allocator, {.packages = packages, .catalog = catalog,
//                                           .material = material, .target = target});
//   auto changed = diagnosis.Update();
//   if (changed && changed.Value().diagnostics) { Show(diagnosis.Diagnostics()); }
//   ...
//   if (diagnosis.HasShaderChanges()) { changed = diagnosis.UpdateShaderErrors(); }
//
// 수명: Sources가 가리키는 것은 이 객체보다 오래 산다. 그래프가 쓰는 의존 패키지를 열고 열어
// 둔다(닫으면 편집할 때마다 다시 읽는다). 소유 스레드 전용이다.
class MaterialDiagnosis final {
public:
    struct Sources {
        EditorPackageSet& packages;
        const MaterialCookCatalog& catalog;
        // Material이나 MaterialInstance다(standIn이 있으면 보지 않는다). 인스턴스면
        // 물려받은 그래프를 자기 static 값으로 본다. 노드는 사슬 끝 머티리얼의 것이다.
        ObjectHandle material{};
        material::MaterialTranslationTarget target{};
        // 셰이더 컴파일 결과를 읽을 표다(없으면 셰이더 오류를 보지 않는다).
        const shader::DevelopmentMaterialBundleTable* shaders = nullptr;
        // 노드 이름에 에셋 이름을 넣는다(없으면 문서의 이름만 쓴다). 이 객체보다 오래 산다.
        const MaterialAssetTitles* titles = nullptr;
        // 다른 창이 적용하지 않은 에셋을 적용한 판으로 읽는다(없으면 열린 판). 이 객체보다 오래
        // 산다.
        AppliedAssetReader* applied = nullptr;
        // 이 창이 고치는 에셋이다. 늘 열린 판을 읽는다.
        AssetId edited{};
        // 함수나 함수 인스턴스를 대신 번역할 임시 객체다(머티리얼과 머티리얼 인스턴스면 null). 이
        // 객체보다 오래 산다.
        MaterialStandIn* standIn = nullptr;
    };

    MaterialDiagnosis(Allocator& allocator, const Sources& sources) noexcept;
    ~MaterialDiagnosis() noexcept;

    MaterialDiagnosis(const MaterialDiagnosis&) = delete;
    MaterialDiagnosis& operator=(const MaterialDiagnosis&) = delete;

    // 지금 그래프를 진단한다. 번역 입력이 지난번과 같으면 번역하지 않는다. 오류: 입력을 모으거나
    // 번역하다 난 시스템 오류(앞 결과는 비운다). 그래프의 잘못은 오류가 아니라 진단이다.
    Result<MaterialDiagnosisChange> Update() noexcept;

    // 뷰포트로 볼 노드다(0이면 없다 — 12.5b절 MED48). 다음 Update가 그 노드만 볼 때의 오류를 함께
    // 찾아 Marks에 더한다.
    void SetViewedNode(Guid node) noexcept {
        viewedNode_ = node;
    }

    // SetViewedNode가 노드를 바꾼 뒤 아직 Update하지 않았는지다.
    bool HasViewChange() const noexcept {
        return !(viewedNode_ == examinedNode_);
    }

    // 지난 Update가 읽은 함수·텍스처·파라미터 모음과 그 부모가 그 뒤에 바뀌었는지다. 머티리얼
    // 자신은 보지 않는다(쓰는 쪽이 문서 revision을 본다).
    bool HasDependencyChanges() const noexcept;

    // 마지막으로 본 뒤 셰이더 컴파일이 또 끝났는지다. 마지막 Update가 실패했으면 거짓이다.
    bool HasShaderChanges() const noexcept;

    // 마지막으로 본 뒤 노드 제목에 보이는 에셋 이름이 바뀌었을 수 있는지다. 마지막 Update가
    // 실패했으면 거짓이다.
    bool HasNameChanges() const noexcept;

    // 셰이더 오류를 다시 고르고 노드 제목을 다시 읽는다. 번역하지 않는다(MES17). 오류: 할당 실패,
    // 머티리얼을 읽지 못함(앞 결과는 비운다).
    Result<MaterialDiagnosisChange> UpdateShaderErrors() noexcept;

    // 같은 조건으로 다른 에셋을 볼 때 쓰는 것이다.
    const MaterialCookCatalog& Catalog() const noexcept {
        return sources_.catalog;
    }

    const material::MaterialTranslationTarget& Target() const noexcept {
        return sources_.target;
    }

    AppliedAssetReader* Applied() const noexcept {
        return sources_.applied;
    }

    // 오류가 먼저, 경고가 나중이다. 그 안에서는 번역기가 낸 순서다. Info는 없다.
    const nodegraph::GraphDiagnosticList& Diagnostics() const noexcept {
        return found_.diagnostics;
    }

    // 노드에 붙일 진단이다: Diagnostics에, 볼 노드에서만 나는 오류를 더했다. 결과 노드에 닿지 않는
    // 노드도 볼 수 있으므로 머티리얼에는 없는 오류가 있다.
    const nodegraph::GraphDiagnosticList& Marks() const noexcept {
        return marks_;
    }

    // 진단 index의 노드 제목이다(노드가 없으면 비었다).
    StringView NodeTitle(usize index) const noexcept {
        return found_.titles[index].View();
    }

    // 진단 index가 난 ShaderSource의 줄들이다(없으면 비었다 — 14.4절 MED94).
    Span<const MaterialCodeMark> CodeMarks(usize index) const noexcept {
        return found_.marks[index].View();
    }

    // 진단 index가 난, 부른 함수 안의 자리다. 이 그래프의 노드에서 난 것이면 비었다.
    const material::MaterialInnerSite& InnerSite(usize index) const noexcept {
        return found_.innerSites[index];
    }

    // CodeMarks의 첫 줄(1부터)이다(없으면 0).
    uint32 SourceLine(usize index) const noexcept {
        const Span<const MaterialCodeMark> marks = CodeMarks(index);
        return marks.IsEmpty() ? 0 : marks[0].line;
    }

    usize ErrorCount() const noexcept {
        return found_.errors;
    }

    usize WarningCount() const noexcept {
        return found_.diagnostics.items.Size() - found_.errors;
    }

    // 오류가 있거나 아직 번역하지 못했으면 비었다.
    const Optional<MaterialStatistics>& Statistics() const noexcept {
        return found_.statistics;
    }

    // 지금 그래프로 컴파일해 둔 셰이더 수다. 오류가 있거나 아직 컴파일하지 않았으면 0이다.
    uint32 ShaderCount() const noexcept {
        return found_.shaderCount;
    }

    // 셰이더로 컴파일하는 원문이다(번역 오류가 있으면 비었다).
    StringView ShaderSource() const noexcept {
        return translated_.source.View();
    }

    // ShaderSource나 진단이 바뀔 때마다 오른다.
    uint64 CodeRevision() const noexcept {
        return codeRevision_;
    }

    // 볼 노드의 원문이다(볼 노드가 없거나 번역 오류가 있으면 비었다 — 시험).
    StringView ViewShaderSource() const noexcept {
        return view_.source.View();
    }

    // 지금까지 번역한 수다(시험).
    uint32 TranslationCount() const noexcept {
        return translations_;
    }

private:
    // 한 번 진단한 결과다.
    struct Findings {
        explicit Findings(Allocator& allocator) noexcept
            : diagnostics(allocator), titles(allocator), marks(allocator), innerSites(allocator),
              source(allocator), locations(allocator), expandedSites(allocator) {
        }

        nodegraph::GraphDiagnosticList diagnostics;
        Array<String> titles;
        // 진단마다 셰이더 원문의 줄들이다.
        Array<Array<MaterialCodeMark>> marks;
        // 진단마다 부른 함수 안의 자리다(없으면 비었다).
        Array<material::MaterialInnerSite> innerSites;
        usize errors = 0;
        Optional<MaterialStatistics> statistics;
        uint32 shaderCount = 0;
        // 번역 결과만 쓴다: 셰이더 원문과 그 줄의 노드다.
        String source;
        Array<material::MaterialSourceLocation> locations;
        // locations의 노드 가운데 함수 안의 것이다.
        Array<material::MaterialExpandedSite> expandedSites;
    };

    // view는 볼 노드의 결과다. 바뀌지 않은 것은 채우지 않고 unchanged·isViewUnchanged로 알린다.
    Result<void> Examine(Findings& out, bool& unchanged, Findings& view,
                         bool& isViewUnchanged) noexcept;
    // node가 0이면 머티리얼, 아니면 그 노드의 보기를 번역한다. countsResources가 참이면 자원 수도
    // 센다.
    Result<void> Translate(const MaterialTranslationPrepared& prepared, Guid node,
                           bool countsResources, Findings& out) noexcept;
    // 머티리얼이나, 함수의 모든 출력(outputs — 머티리얼이면 비었다)을 번역한다.
    Result<void> TranslateResult(const MaterialTranslationPrepared& prepared,
                                 Span<const Guid> outputs, Findings& out) noexcept;
    // 출력마다의 결과를 합친다. 같은 진단은 하나만 남긴다. 원문과 자원 수는 처음 것이다.
    static Result<void> MergeOutputs(Span<Findings> found, Findings& out) noexcept;
    // 번역할 머티리얼이나 인스턴스다. 함수면 임시 머티리얼을 다시 채운다.
    Result<ObjectHandle> OpenTranslated() const noexcept;
    // 함수의 출력 노드를 위에서부터 담되, 보고 있는 출력을 맨 앞에 둔다. 머티리얼이면 비운다.
    Result<void> ListOutputs(const NamePool& names, Array<Guid>& out) const noexcept;
    Result<void> ReadStatistics(const material::MaterialTranslation& translation,
                                Findings& out) const noexcept;
    // from의 severity 진단을 노드 제목과 함께 out에 더한다. inner는 함수 안에서 난 from의 진단이다.
    Result<void> Collect(const nodegraph::GraphDocument& document,
                         const nodegraph::GraphDiagnosticList& from,
                         Span<const material::MaterialDiagnosticInnerSite> inner,
                         Span<const material::MaterialExpandedSite> sites,
                         nodegraph::GraphDiagnosticSeverity severity, Findings& out) const noexcept;
    // 번역한 머티리얼(사슬 끝)이나 함수의 지금 판이다.
    Result<ObjectHandle> OpenRoot() const noexcept;
    // findings의 노드 제목을 다시 읽는다.
    Result<void> RefreshTitles(Findings& findings) const noexcept;
    // 셰이더 오류와 번역 결과를 합쳐 found_를 바꾼다.
    Result<MaterialDiagnosisChange> Present() noexcept;
    // translated에 그 원문의 셰이더 결과를 더해 out에 담는다. verdict는 셰이더 결과다.
    Result<void> Combine(const Findings& translated, Findings& out,
                         MaterialShaderVerdict& verdict) const noexcept;
    Result<void> AddShaderErrors(const Findings& translated, Span<const MaterialErrorLine> errors,
                                 Findings& out) const noexcept;
    // material의 진단과 view에만 있는 오류를 out에 담는다.
    static Result<void> JoinMarks(const Findings& material, const Findings& view,
                                  nodegraph::GraphDiagnosticList& out) noexcept;
    // found_의 오류가 마지막에 알린 것과 다르면 기억하고 true다.
    Result<bool> NoteErrors(MaterialShaderVerdict verdict) noexcept;
    // 노드의 제목이다(에셋 이름까지).
    Result<void> ReadTitle(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                           nodegraph::GraphNodeTitle& out) const noexcept;
    static Result<void> AddFinding(const nodegraph::GraphDiagnostic& diagnostic, String&& title,
                                   Span<const MaterialCodeMark> marks,
                                   const material::MaterialInnerSite& inner,
                                   Findings& out) noexcept;
    MaterialDiagnosisChange Compare(const Findings& next) const noexcept;

    Allocator& allocator_;
    Sources sources_;
    // 마지막 번역의 결과다.
    Findings translated_;
    // 볼 노드의 마지막 번역 결과다(볼 노드가 없으면 비었다).
    Findings view_;
    // 보이는 결과다(셰이더 오류를 더했다).
    Findings found_;
    nodegraph::GraphDiagnosticList marks_;
    // 마지막에 알린 오류와 그것이 셰이더 오류인지다.
    Array<MaterialErrorLine> reported_;
    bool reportedShaders_ = false;
    // 마지막 Update가 성공했는지다. 실패한 뒤 셰이더 결과만 다시 보면 오류 없음이 된다.
    bool examined_ = false;
    // 마지막으로 본 셰이더 실패 목록의 순번이다.
    uint64 shaderRevision_ = 0;
    // 마지막으로 제목을 읽은 에셋 이름의 번호다.
    uint64 namesRevision_ = 0;
    // 지난번 번역 입력의 키와 노드 속성의 해시다(결과 노드가 없었거나 실패했으면 비었다). 키는
    // 파라미터 기본값처럼 셰이더에 들지 않는 값을 빼지만 진단은 그 값도 본다.
    Optional<ContentHash> key_;
    ContentHash properties_{};
    Guid viewedNode_{};
    // 마지막 Update가 본 viewedNode_다.
    Guid examinedNode_{};
    // 마지막으로 번역한 함수의 출력 노드다(머티리얼이면 비었다).
    Array<Guid> outputs_;
    // 노드를 가진 에셋이다(Sources::material이 인스턴스면 사슬의 끝 — 첫 번역 뒤).
    AssetId asset_{};
    MaterialDependencies dependencies_;
    uint32 translations_ = 0;
    uint64 codeRevision_ = 1;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
