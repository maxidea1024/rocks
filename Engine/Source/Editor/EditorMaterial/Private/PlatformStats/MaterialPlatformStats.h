#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformColumn.h"
#include "MaterialPlatformShaders.h"
#include "MaterialPlatforms.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;
class MaterialCookCatalog;

} // namespace rocks

namespace rocks::nodegraph {

struct GraphDocument;

} // namespace rocks::nodegraph

namespace rocks::shader {

class DevelopmentShaderStatisticsTable;

} // namespace rocks::shader

namespace rocks::editor {

class MaterialAssetTitles;
class MaterialPlatformChoice;

// 머티리얼 하나를 고른 형식과 품질마다 번역하고 대표 셰이더의 명령 수를 모은다
// (Docs/Design/MaterialEditor 14.6절 MED93·MED100 — UE FMaterialStats). 화면을 모른다. 보이는
// 동안만 일하고, 프레임마다 열 하나를 번역한다. 새 결과는 모든 열을 번역한 뒤 한꺼번에 바뀐다.
//
// 사용 예(프레임마다):
//   stats.Update(diagnosedCount, canReadGraph, isTabShown, platform::MonotonicNanoseconds());
//   if (stats.Revision() != shown) {
//       shown = stats.Revision();
//       (void)BuildMaterialPlatformTable(allocator, stats.View(), table);
//   }
//   ...
//   stats.Stop();   // 요청을 거둔다
//
// 수명: Sources가 가리키는 것은 Stop까지 산다. allocator는 요청과 묶음에도 쓰므로 여러 스레드의
// 할당을 받고 프로세스가 끝날 때까지 산다(DevelopmentShaderStatistics.h). 소유 스레드 전용이다.
class MaterialPlatformStats final {
public:
    struct Sources {
        EditorPackageSet& packages;
        const AssetIndex& index;
        const MaterialCookCatalog& catalog;
        // Material 객체다.
        ObjectHandle material{};
        SharedPtr<const MaterialPlatforms> platforms;
        const MaterialPlatformChoice& choice;
        shader::DevelopmentShaderStatisticsTable& table;
        // 노드 이름에 에셋 이름을 넣는다(없으면 문서의 이름만 쓴다).
        const MaterialAssetTitles* titles = nullptr;
        // 머티리얼의 이름을 읽는다. 실패하면 이름이 비었다.
        Delegate<Result<void>(String&)> readName{};
    };

    // 편집이 이어질 때 다시 시작하는 가장 짧은 간격이다(UE와 같다).
    static constexpr uint64 RestartIntervalNanoseconds = 1'500'000'000ull;

    // platforms는 null이 아니다.
    MaterialPlatformStats(Allocator& allocator, Sources&& sources) noexcept;
    ~MaterialPlatformStats() noexcept;

    MaterialPlatformStats(const MaterialPlatformStats&) = delete;
    MaterialPlatformStats& operator=(const MaterialPlatformStats&) = delete;

    // materialRevision은 그래프나 의존 에셋을 다시 읽을 때가 될 때마다 커지는 수다(0이면 아직 읽지
    // 않는다). canRead가 거짓이면(노드를 끄는 중) 번역하지 않는다.
    void Update(uint64 materialRevision, bool canRead, bool isShown, uint64 now) noexcept;
    // 다음 Update가 할 일이 있는가다.
    bool NeedsFrames(uint64 materialRevision, bool canRead, bool isShown,
                     uint64 now) const noexcept;

    // 요청을 거두고 멈춘다(여러 번 불러도 된다). 마지막 결과는 남는다.
    void Stop() noexcept;

    // View가 바뀔 때마다 커진다(처음 1).
    uint64 Revision() const noexcept {
        return revision_;
    }

    // 다음 Update까지 유효하다.
    MaterialPlatformStatsView View() const noexcept;

    const MaterialPlatforms& Platforms() const noexcept {
        return *sources_.platforms;
    }

    // 번역이나 답을 기다리는 열이 있는가다(시험·self-test).
    bool IsWorking() const noexcept;

    // 지금까지 번역한 열의 수다(시험).
    uint32 TranslationCount() const noexcept {
        return translations_;
    }

private:
    // 한 번 모은 결과다.
    struct Batch {
        explicit Batch(Allocator& allocator) noexcept
            : columns(allocator), shaders(allocator), materialName(allocator) {
        }

        Array<MaterialPlatformColumn> columns;
        Array<MaterialPlatformShader> shaders;
        String materialName;
        bool hasPlatform = false;
        bool hasQuality = false;
    };

    bool WantsBatch(uint64 materialRevision, uint64 now) const noexcept;
    // 고른 열을 비운 채로 만든다.
    Result<void> BeginBatch() noexcept;
    // next_의 열 하나를 번역한다. 못 한 까닭은 그 열의 errors에 남긴다. 오류: 할당 실패.
    Result<void> TranslateColumn(MaterialPlatformColumn& column) noexcept;
    Result<void> MakeRequest(MaterialPlatformColumn& column) const noexcept;
    void FinishBatch() noexcept;
    // 보이는 열의 요청을 모두 올린다.
    void Submit() noexcept;
    void Withdraw() noexcept;
    void ReadAnswers() noexcept;
    // 답에 든 셰이더의 오류를 shaderErrors에 쓴다. 오류: 할당 실패, 머티리얼을 읽지 못함.
    Result<void> ReadShaderErrors(MaterialPlatformColumn& column) const noexcept;
    // "노드: 경로와 글"을 out에 더한다.
    Result<void> AddError(const nodegraph::GraphDocument& document,
                          const MaterialPlatformColumn& column, Guid node, StringView message,
                          Array<String>& out) const noexcept;

    Allocator& allocator_;
    Sources sources_;
    // 0은 표에 등록하지 않았거나 멈췄다.
    uint64 client_ = 0;
    Batch shown_;
    // 번역하는 중인 결과와 다음에 번역할 열이다.
    Optional<Batch> next_;
    usize nextColumn_ = 0;
    // 마지막으로 시작한 때의 것이다. 0은 시작한 적이 없다.
    uint64 startedMaterial_ = 0;
    uint64 startedChoice_ = 0;
    uint64 startedAt_ = 0;
    // shown_의 요청이 표에 있는가다.
    bool isSubmitted_ = false;
    bool isServed_ = false;
    uint64 seenAnswers_ = 0;
    uint64 revision_ = 1;
    uint32 translations_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
