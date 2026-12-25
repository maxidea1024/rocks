#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialDependencies.h"
#include "MaterialPlatformColumn.h"
#include "MaterialPlatformShaders.h"
#include "MaterialPlatformTranslation.h"
#include "MaterialPlatforms.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::shader {

class DevelopmentShaderStatisticsTable;

} // namespace rocks::shader

namespace rocks::editor {

class MaterialPlatformChoice;

// 머티리얼이나 인스턴스 하나를 고른 형식과 품질마다 번역하고 대표 셰이더의 명령 수를 모은다.
// listDerived가 있으면 고른 대로 파생 인스턴스도 같이 한다(Docs/Design/MaterialEditor 14.6절
// MED93·MED100, 15.5b절 — UE FMaterialStats). 화면을 모른다. 보이는 동안만 일하고, 프레임마다 열
// 하나를 번역한다. 새 결과는 모든 열을 번역한 뒤 한꺼번에 바뀐다.
//
// 사용 예(프레임마다):
//   stats.Update(diagnosedCount, document.Revision(), canReadGraph, isTabShown,
//                platform::MonotonicNanoseconds());
//   if (stats.Revision() != shown) {
//       shown = stats.Revision();
//       (void)BuildMaterialPlatformTable(allocator, stats.View(), table);
//   }
//   ...
//   stats.Stop();   // 요청을 거둔다
//
// 수명: Sources가 가리키는 것은 Stop까지 산다. 셰이더 스레드에 넘기는 요청과 묶음은
// MaterialShaderAllocator에 잡으므로 Stop 뒤에 남아도 된다. 소유 스레드 전용이다.
class MaterialPlatformStats final {
public:
    struct Sources {
        MaterialPlatformSources translation;
        const MaterialPlatformChoice& choice;
        shader::DevelopmentShaderStatisticsTable& table;
        // 에셋의 이름을 읽는다. 실패하면 이름이 비었다.
        Delegate<Result<void>(String&)> readName{};
        // 파생 인스턴스를 뒤에 더한다(ListMaterialDerivedInstances). 없으면 고른 것과 상관없이
        // 파생 인스턴스를 보지 않는다.
        Delegate<Result<void>(Array<MaterialPlatformSubject>&)> listDerived{};
    };

    // 편집이 이어질 때 다시 시작하는 가장 짧은 간격이다(UE와 같다).
    static constexpr uint64 RestartIntervalNanoseconds = 1'500'000'000ull;
    // 번역하는 중에 그래프가 바뀌면 처음부터 다시 하는 횟수의 한도다. 한 결과의 열이 서로 다른
    // 그래프에서 나오지 않게 하되, 편집이 끊이지 않아도 언젠가는 끝난다.
    static constexpr uint32 MaximumRestarts = 4;

    MaterialPlatformStats(Allocator& allocator, Sources&& sources) noexcept;
    ~MaterialPlatformStats() noexcept;

    MaterialPlatformStats(const MaterialPlatformStats&) = delete;
    MaterialPlatformStats& operator=(const MaterialPlatformStats&) = delete;

    // materialRevision은 그래프나 의존 에셋을 다시 읽을 때가 될 때마다 커지는 수다(0이면 아직 읽지
    // 않는다). documentRevision은 문서가 바뀔 때마다 커지는 수다. 이것만 바뀌면 새로 시작하지는
    // 않지만(Live Update가 꺼진 동안의 편집), 번역하는 중이면 처음부터 다시 한다. canRead가
    // 거짓이면(노드를 끄는 중) 번역하지 않는다.
    void Update(uint64 materialRevision, uint64 documentRevision, bool canRead, bool isShown,
                uint64 now) noexcept;
    // 다음 Update가 할 일이 있는가다.
    bool NeedsFrames(uint64 materialRevision, uint64 documentRevision, bool canRead, bool isShown,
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
        return *sources_.translation.platforms;
    }

    // materialRevision과 지금 고른 것의 결과가 아직 다 오지 않았는가다(시험·self-test).
    bool IsWorking(uint64 materialRevision) const noexcept;

    // 지금까지 번역한 열의 수다(시험).
    uint32 TranslationCount() const noexcept {
        return translations_;
    }

private:
    // 한 번 모은 결과다.
    struct Batch {
        explicit Batch(Allocator& allocator) noexcept
            : subjects(allocator), columns(allocator), shaders(allocator) {
        }

        // subject의 cell번째(형식과 품질의 차례) 열의 번호다. 중복을 빼기 전에만 맞다.
        usize ColumnOf(usize cell, usize subject) const noexcept {
            const usize checked = subjects.Size() - listedSubjects;
            return subject < listedSubjects
                       ? cell * listedSubjects + subject
                       : listedColumns + cell * checked + subject - listedSubjects;
        }

        // 첫째는 창의 에셋이고 나머지는 파생 인스턴스다.
        Array<MaterialPlatformSubject> subjects;
        // 표에 보일 대상의 수다. 나머지는 오류만 알린다.
        usize listedSubjects = 0;
        // 표에 보일 열이 먼저다.
        Array<MaterialPlatformColumn> columns;
        usize listedColumns = 0;
        Array<MaterialPlatformShader> shaders;
        bool hasPlatform = false;
        bool hasQuality = false;
    };

    // 파생 인스턴스를 보는 중인가다.
    bool FollowsDerived() const noexcept;
    // 보는 파생 인스턴스나 그 목록이 바뀌었는가다.
    bool HasDerivedChanges() const noexcept;
    // 목록을 읽은 뒤에 색인이 바뀌었는가다. 목록까지 바뀌었는지는 CheckList가 안다.
    bool HasIndexChanges() const noexcept;
    bool WantsList(uint64 now) const noexcept;
    // 목록을 다시 읽어 견준다. 다른 에셋을 저장할 때마다 모두 다시 번역하지 않기 위해서다.
    void CheckList(uint64 now) noexcept;
    // 창의 에셋과, 보는 중이면 파생 인스턴스를 더한다.
    Result<void> ListSubjects(Array<MaterialPlatformSubject>& out) noexcept;
    bool WantsBatch(uint64 materialRevision, uint64 documentRevision, uint64 now) const noexcept;
    // 고른 열을 비운 채로 만든다.
    Result<void> BeginBatch() noexcept;
    Result<void> CollectSubjects(Batch& batch) noexcept;
    // [first, end)의 대상마다 고른 형식과 품질의 열을 더한다.
    Result<void> AddColumns(Batch& batch, usize first, usize end) const noexcept;
    // next_의 열 하나를 번역한다. 못 한 까닭은 그 열의 errors에 남긴다. 오류: 할당 실패.
    Result<void> TranslateColumn(MaterialPlatformColumn& column) noexcept;
    Result<void> MakeRequest(Span<const MaterialPlatformShader> shaders,
                             MaterialPlatformColumn& column) const noexcept;
    // 앞의 파생 인스턴스와 셰이더가 모두 같은 파생 인스턴스를 뺀다.
    Result<void> DropSameInstances(Batch& batch) const noexcept;
    Result<void> FinishBatch() noexcept;
    // 보이는 열의 요청을 모두 올린다.
    void Submit() noexcept;
    void Withdraw() noexcept;
    void ReadAnswers() noexcept;
    // 답에 든 셰이더의 오류를 shaderErrors에 쓴다. 오류: 할당 실패, 머티리얼을 읽지 못함.
    Result<void> ReadShaderErrors(MaterialPlatformColumn& column) const noexcept;

    Allocator& allocator_;
    Sources sources_;
    // 번역에 쓴 파생 인스턴스와 그때의 색인이다.
    MaterialDependencies derived_;
    uint64 derivedIndex_ = 0;
    // 목록을 마지막으로 읽은 때와, 그 목록이 번역한 것과 다른가다.
    uint64 listedAt_ = 0;
    bool isListChanged_ = false;
    // 0은 표에 등록하지 않았거나 멈췄다.
    uint64 client_ = 0;
    Batch shown_;
    // 번역하는 중인 결과와 다음에 번역할 열이다.
    Optional<Batch> next_;
    usize nextColumn_ = 0;
    // next_를 그래프가 바뀌어 다시 시작한 횟수다.
    uint32 restarts_ = 0;
    // 마지막으로 시작한 때의 것이다. 0은 시작한 적이 없다.
    uint64 startedMaterial_ = 0;
    uint64 startedDocument_ = 0;
    uint64 startedChoice_ = 0;
    uint64 startedAt_ = 0;
    // 다시 시작할 한도를 넘겨, shown_의 열이 서로 다른 그래프에서 나왔을 수 있는가다. 간격이 지나면
    // 다시 한다.
    bool isMixed_ = false;
    // shown_의 요청이 표에 있는가다.
    bool isSubmitted_ = false;
    bool isServed_ = false;
    uint64 seenAnswers_ = 0;
    uint64 revision_ = 1;
    uint32 translations_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
