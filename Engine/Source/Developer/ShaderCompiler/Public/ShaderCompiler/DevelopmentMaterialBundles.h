#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/Sync.h>
#include <ShaderCompiler/DevelopmentMaterialResults.h>
#include <ShaderCompiler/MaterialShaderBundleSource.h>

// 개발 실행의 머티리얼 셰이더 묶음 표다(Docs/Design/MaterialSystem 11.6절 SP-AS6 MDS2·"MDS-1 세부",
// ShaderSystem 16.3절). 에디터 패키지 원천 모드에서 머티리얼 쪽(MaterialCook 원천 구독자)이 준비한
// 머티리얼의 묶음을 불변 snapshot으로 올리고, Development 셰이더 공급자가 그 snapshot으로 Project
// 라이브러리를 다시 만든다(UE 에디터가 로드한 머티리얼의 셰이더 맵을 셰이더 컴파일 관리자로
// 비동기 컴파일하는 것에 대응). 셰이더 시스템은 머티리얼을 모르므로 표는 여기 두고 머티리얼 쪽이
// 채운다(16.5절 SSD87과 같은 방향).
//
// 사용 예(올리는 쪽 — 머티리얼 원천 구독자):
//   auto made = SharedPtr<DevelopmentMaterialBundleSnapshot>::TryMake(allocator, allocator);
//   if (!made) { return made.Error(); }
//   for (const SharedPtr<const DevelopmentMaterialBundle>& bundle : held) {   // 공유 사본
//       if (auto added = made.Value()->AddShared(bundle); !added) { return added; }
//   }
//   (void)shader::DevelopmentMaterialBundles().Publish(Move(made.Value()));
//   ... 모듈 종료 ...
//   shader::DevelopmentMaterialBundles().Reset();     // 올린 쪽 모듈이 내려가기 전
//
// 사용 예(읽는 쪽 — 공급자 다시 만들기 스레드):
//   uint64 done = 0;
//   while (!stopping) {
//       if (!table.WaitForChange(done, IdleMilliseconds)) { continue; }
//       DevelopmentMaterialBundleCurrent current = table.Current();
//       Array<MaterialShaderBundle> views(allocator);
//       (void)current.snapshot->Views("D3D12_SM6", views);   // 빌린 값 — snapshot이 사는 동안
//       ... Rebuild ...
//       done = current.generation;
//   }
//
// 칸: 묶음을 올리는 쪽은 둘이다(머티리얼 원천, 머티리얼 에디터의 노드 미리보기 —
// Docs/Design/MaterialEditor 12.5b절 MED44). 칸마다 올리는 쪽이 하나이고, 읽는 쪽은 두 칸을 이은
// snapshot 하나를 본다. 한쪽이 다시 올려도 다른 쪽의 묶음은 그대로다. 같은 묶음이 두 칸에 있으면
// 라이브러리를 만들 때 하나로 합친다.
//
// 수명: snapshot과 묶음의 allocator는 프로세스가 끝날 때까지 산다(MaterialCook의
// MaterialCookAllocator처럼 부수지 않는 정적 allocator). Reset 뒤에도 공급자의 다시 만들기
// 스레드가 꺼내 둔 snapshot을 쥐고 있을 수 있다.
//
// 스레드: 표의 모든 함수는 어느 스레드에서나 부르고 짧은 잠금만 잡는다. snapshot은 올린 뒤 바꾸지
// 않으므로 여러 스레드가 함께 읽는다.
namespace rocks::shader {

// 묶음 하나의 소유 사본이다(MaterialShaderBundle의 빌린 값을 복사한다).
struct ROCKS_SHADERCOMPILER_API DevelopmentMaterialBundle {
    explicit DevelopmentMaterialBundle(Allocator& allocator) noexcept
        : formatId(allocator), source(allocator), traits(allocator), vertexInputTypes(allocator) {
    }

    String formatId;
    ContentHash shaderSetId{};
    // 생성 원문(/Engine/Generated/Material.rsh 텍스트)이다.
    String source;
    // MaterialShaderTraits 정규 바이트다.
    Array<uint8> traits;
    Array<VertexInputTypeId> vertexInputTypes;
    AssetId asset{};

    // 빌린 값이다(이 사본이 사는 동안 유효하다).
    ROCKS_SHADERCOMPILER_API MaterialShaderBundle View() const noexcept;
};

// bundle의 공유 사본을 allocator에 만든다(여러 snapshot이 같은 사본을 가리킨다 — 다시 올리기는
// 포인터 복사다, MaterialSystem 11.6절 "MDS-2 구현 세부"). 오류: 형식 id가 비었거나 원문이 빔
// InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_SHADERCOMPILER_API Result<SharedPtr<const DevelopmentMaterialBundle>>
MakeDevelopmentMaterialBundle(Allocator& allocator, const MaterialShaderBundle& bundle) noexcept;

// 묶음을 올리는 쪽이다.
enum class DevelopmentMaterialChannel : uint8 {
    // 준비한 머티리얼이다.
    Materials = 0,
    // 머티리얼 에디터의 노드 그림이다.
    NodePreviews = 1
};

inline constexpr usize DevelopmentMaterialChannelCount = 2;

// 올린 뒤 바꾸지 않는 묶음 목록이다(공유 사본의 포인터 목록).
class ROCKS_SHADERCOMPILER_API DevelopmentMaterialBundleSnapshot final {
public:
    explicit DevelopmentMaterialBundleSnapshot(Allocator& allocator) noexcept
        : bundles_(allocator) {
    }

    DevelopmentMaterialBundleSnapshot(const DevelopmentMaterialBundleSnapshot&) = delete;
    DevelopmentMaterialBundleSnapshot& operator=(const DevelopmentMaterialBundleSnapshot&) = delete;

    // 묶음 하나의 공유 사본을 만들어 끝에 더한다(올리기 전에만 — 사본은 snapshot allocator).
    // 오류: 형식 id가 비었거나 원문이 빔 InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> Add(const MaterialShaderBundle& bundle) noexcept;

    // 공유 사본을 끝에 더한다(올리기 전에만). 오류: null InvalidArgument, 할당 실패 OutOfMemory.
    Result<void> AddShared(SharedPtr<const DevelopmentMaterialBundle> bundle) noexcept;

    // other의 공유 사본을 모두 끝에 더한다(올리기 전에만). 오류: 할당 실패.
    Result<void> AddAll(const DevelopmentMaterialBundleSnapshot& other) noexcept;

    // formatId의 묶음을 빌린 값으로 out 끝에 더한다(out은 먼저 비운다 — 이 snapshot이 사는 동안
    // 유효하다). 오류: 할당 실패.
    Result<void> Views(StringView formatId, Array<MaterialShaderBundle>& out) const noexcept;

    // 묶음 id(MaterialShaderBundleId)가 formatId 묶음 가운데 있는가.
    bool Contains(StringView formatId, uint64 bundleId) const noexcept;

    // 묶음 포인터 목록이다(모두 null이 아니다).
    Span<const SharedPtr<const DevelopmentMaterialBundle>> Bundles() const noexcept {
        return bundles_.View();
    }

    Allocator& GetAllocator() const noexcept {
        return bundles_.GetAllocator();
    }

private:
    Array<SharedPtr<const DevelopmentMaterialBundle>> bundles_;
};

// 표의 지금 값이다(snapshot은 처음엔 null, 세대는 Publish마다 1씩 오른다 — 처음 0).
struct ROCKS_SHADERCOMPILER_API DevelopmentMaterialBundleCurrent {
    // 모든 칸을 이은 묶음이다.
    SharedPtr<const DevelopmentMaterialBundleSnapshot> snapshot;
    uint64 generation = 0;
    // 칸마다 마지막으로 올린 세대다(올린 적이 없으면 0). 다시 만들기 결과의 세대가 이보다 작지
    // 않으면 그 칸은 모두 컴파일해 보았다.
    uint64 channelGenerations[DevelopmentMaterialChannelCount] = {};
    // 칸마다 올린 묶음이다.
    SharedPtr<const DevelopmentMaterialBundleSnapshot> channels[DevelopmentMaterialChannelCount];

    // builtGeneration 세대까지 다시 만든 결과가 이 묶음의 지금 판정인가다: 묶음을 가진 칸이 그 뒤로
    // 다시 올라가지 않았다. 다른 칸만 새로 올렸으면 앞 결과가 그대로 맞다.
    bool IsJudged(StringView formatId, uint64 bundleId, uint64 builtGeneration) const noexcept;

    uint64 GenerationOf(DevelopmentMaterialChannel channel) const noexcept {
        return channelGenerations[static_cast<usize>(channel)];
    }
};

// 마지막에 끝낸 다시 만들기의 결과다(처음엔 null, 순번은 올릴 때마다 1씩 오른다 — 처음 0).
struct DevelopmentMaterialResultsCurrent {
    SharedPtr<const DevelopmentMaterialResults> results;
    uint64 revision = 0;
    // 다시 만든 묶음 snapshot의 세대다. 그 snapshot에 있고 실패에 없는 묶음은 컴파일됐다.
    uint64 generation = 0;
    // 다시 만들기를 마지막으로 끝낸 세대다(generation보다 작지 않다). 취소했거나 다 알지 못해
    // results를 바꾸지 않은 것도 센다: generation과 이 값 사이에 올린 묶음은 다음에 다시 올릴
    // 때까지 컴파일되지 않는다.
    uint64 finishedGeneration = 0;
};

class ROCKS_SHADERCOMPILER_API DevelopmentMaterialBundleTable final {
public:
    DevelopmentMaterialBundleTable() noexcept = default;
    DevelopmentMaterialBundleTable(const DevelopmentMaterialBundleTable&) = delete;
    DevelopmentMaterialBundleTable& operator=(const DevelopmentMaterialBundleTable&) = delete;

    // snapshot을 channel의 지금 값으로 두고 세대를 1 올린 뒤 기다리는 쪽을 깨운다. 올린 세대를
    // 돌려준다. 다른 칸에 묶음이 있으면 이은 목록을 snapshot의 allocator에 만든다.
    // 오류: null snapshot InvalidArgument, 할당 실패 OutOfMemory(표는 그대로다).
    Result<uint64>
    Publish(SharedPtr<const DevelopmentMaterialBundleSnapshot> snapshot,
            DevelopmentMaterialChannel channel = DevelopmentMaterialChannel::Materials) noexcept;

    DevelopmentMaterialBundleCurrent Current() const noexcept;

    uint64 Generation() const noexcept;

    // 세대가 afterGeneration보다 커질 때까지 timeoutMilliseconds까지 기다린다. 커졌으면 true다(시간
    // 초과는 기다림의 상한일 뿐 — 판정에 쓰지 않는다).
    bool WaitForChange(uint64 afterGeneration, uint32 timeoutMilliseconds) const noexcept;

    // generation 세대 snapshot의 다시 만들기가 끝났다: 묶음별 결과를 지금 값으로 두고 순번을
    // 올린다. 공급자가 부른다. 오류: null InvalidArgument.
    Result<uint64> PublishResults(SharedPtr<const DevelopmentMaterialResults> results,
                                  uint64 generation) noexcept;

    // generation 세대의 다시 만들기가 결과 없이 끝났다(취소, 실패). 결과와 순번은 그대로다.
    // 공급자가 부른다.
    void NoteStopped(uint64 generation) noexcept;

    // 마지막 다시 만들기의 결과다. 취소한 다시 만들기는 finishedGeneration만 바꾼다.
    DevelopmentMaterialResultsCurrent Results() const noexcept;

    // Results의 순번만 읽는다(프레임마다 바뀜을 볼 때).
    uint64 ResultsRevision() const noexcept;

    // 결과를 놓는다(순번은 오른다). 공급자가 자기 allocator가 사라지기 전에 부른다.
    void ResetResults() noexcept;

    // channel의 snapshot을 놓는다(세대는 그대로, 다른 칸은 남는다). 올린 쪽 모듈이 내려가기 전에
    // 부른다. 읽는 쪽이 쥔 사본은 남으므로 allocator를 부수어도 되는 때는 아니다(위 수명).
    void Reset(DevelopmentMaterialChannel channel = DevelopmentMaterialChannel::Materials) noexcept;

private:
    mutable platform::Mutex gate_;
    mutable platform::ConditionVariable changed_;
    // 칸마다 올린 값이다.
    SharedPtr<const DevelopmentMaterialBundleSnapshot> channels_[DevelopmentMaterialChannelCount];
    uint64 channelGenerations_[DevelopmentMaterialChannelCount] = {};
    // 칸을 이은 값이다. 묶음이 있는 칸이 하나면 그 칸의 snapshot이다.
    SharedPtr<const DevelopmentMaterialBundleSnapshot> snapshot_;
    uint64 generation_ = 0;
    SharedPtr<const DevelopmentMaterialResults> results_;
    uint64 resultsRevision_ = 0;
    uint64 resultsGeneration_ = 0;
    uint64 finishedGeneration_ = 0;
};

// 프로세스 표 하나다(ShaderCompiler 모듈 소유 — 머티리얼 쪽이 올리고 공급자가 읽는다).
ROCKS_SHADERCOMPILER_API DevelopmentMaterialBundleTable& DevelopmentMaterialBundles() noexcept;

} // namespace rocks::shader
