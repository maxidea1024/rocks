#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Graphics/Device.h>
#include <Platform/Sync.h>
#include <RenderBase/BuiltinResources.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/PipelineCreationLog.h>
#include <RenderBase/ProjectBundlePublication.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/ShaderSetSlot.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderTypeRegistry.h>

// 엔진 호스트의 셰이더 연결이다(Docs/Design/RenderBase 9.12절 RR11).
//
// - EngineShaderHost: 엔진 호스트가 하나 만드는 호스트 서비스다. 셰이더 타입 등록부(각 모듈이
//   Startup에서 등록 — ShaderSystem SSD3), 원문 디렉터리 표(UE AddShaderSourceDirectoryMapping
//   대응 — 공급자만 읽는다), 공급자 자리(SX14), 쿠킹 라이브러리 원천 자리를 가진다.
// - EngineRenderResources: 렌더 lane 시작 단계에서 엔진 셰이더 집합과 내장 자원 팩을 연다.
// - CookedShaderLibrarySource: 쿠킹 라이브러리(매니페스트 v2·.rshl) 원천 interface다. 구현은
//   CookedManifestShaderLibraries(RenderBase/CookedManifestShaderLibraries.h)다.
//
// 사용 예(엔진 호스트):
//   render::EngineShaderHost shaders(allocator);
//   (void)shaders.Registry().Register(MyExecutableShaderTypes);     // 실행 파일 자신의 타입
//   (void)shaders.AddSourceDirectory("/Plugin/Sandbox", directory);
//   (void)shaders.Attach(loader.Services());          // StartPhase(PostConfigInit) 전
//   ... 모듈 시작(Engine::Initialize — 각 모듈이 등록, 개발 구성은 공급자 모듈이 붙는다) ...
//   if (!shaders.Freeze()) { ... }                     // 렌더 lane 시작 전
//   ... 렌더 lane(처리기 OnLaneStart가 EngineRenderResources::Open) ... 엔진 종료 ...
//   shaders.Detach(loader.Services());                 // 모든 묶음 종료 뒤
//
// 사용 예(렌더 lane 처리기):
//   Result<void> OnLaneStart(render::RenderLaneContext& context) noexcept override {
//       return resources_.Open(context.Device(), shaders_);
//   }
//   void OnLaneStop(render::RenderLaneContext& context) noexcept override {
//       resources_.Retire(context.Device());
//   }
namespace rocks {

class HostServices;

} // namespace rocks

namespace rocks::render {

// 원문 디렉터리 표의 최대 항목 수다.
inline constexpr usize MaxShaderSourceDirectories = 16;

// 원문 디렉터리 하나다(가상 루트 → 디스크 폴더).
struct ShaderSourceDirectory {
    StringView virtualRoot;
    StringView directory;
};

// 엔진 셰이더 준비 진행을 받는 곳이다(9.12절 6항 — 진행 보고 PG5). added는 컴파일할 job 수,
// finished는 끝난 job 수(너겟 적중 포함)이고 공급자의 아무 스레드에서 불린다. 받는 곳은 잠금 없는
// 일만 한다(예: ProgressCounter의 AddTotal·Add).
struct ShaderPreparationProgress {
    void (*added)(void* context, uint64 jobs) noexcept = nullptr;
    void (*finished)(void* context, uint64 jobs) noexcept = nullptr;
    void* context = nullptr;
};

// 쿠킹 라이브러리 원천이다(9.12절 3항, ShaderSystem 16.1절 SSD47). 호스트가 AttachCookedLibraries로
// 붙인다. 구현은 매니페스트 v2를 읽는 CookedManifestShaderLibraries다(시험은 가짜 원천).
// EngineRenderResources::Open이 SelectCookedShaderFormat으로 장치 형식을 고를 때 쓴다. 모든 호출은
// 렌더 lane 스레드(또는 장치 소유 스레드) 하나에서 차례로 온다.
class CookedShaderLibrarySource {
public:
    // 쿠킹한 출시 backend 순서(매니페스트 머리 graphicsBackends — 런타임 장치 시도 순서)다. 빈
    // 목록이면 셰이더 없는 쿠킹이다. 원천이 사는 동안 유효하다.
    virtual Span<const graphics::Backend> Backends() const noexcept = 0;

    // 쿠킹한 개발 미리보기 backend(매니페스트 v7 preview 표시 — Docs/Design/Renderer 31.10절
    // RS8c2)다. 장치 시도 순서에는 들지 않고, 그 backend 장치를 직접 고른 실행만 쓴다. 원천이 사는
    // 동안 유효하다.
    virtual Span<const graphics::Backend> PreviewBackends() const noexcept = 0;

    // backend(출시·미리보기)의 선호 순서 형식 id(매니페스트 머리 shaderFormats)다. 쿠킹에 그
    // backend가 없으면 빈 목록이다. 원천이 사는 동안 유효하다.
    virtual Span<const StringView> Formats(graphics::Backend backend) const noexcept = 0;

    // formatId·library의 라이브러리 byte를 out에 담는다. 그 항목이 없으면 NotFound(형식 선택이 다음
    // 형식으로 넘어간다), 크기·SHA-256 불일치·파일 없음은 손상(InvalidArgument — Problem에
    // CorruptPackage 설명), 읽기 실패는 그 오류다.
    virtual Result<void> ReadLibrary(StringView formatId, shader::ShaderLibraryKind library,
                                     Array<uint8>& out) noexcept = 0;

    // 마지막 ReadLibrary 실패의 영어 설명이다(없으면 빈 값). 다음 ReadLibrary까지 유효하다.
    virtual StringView Problem() const noexcept = 0;

protected:
    ~CookedShaderLibrarySource() = default;
};

class ROCKS_RENDERBASE_API EngineShaderHost final {
public:
    // allocator는 등록부·표 저장소용이며 이 객체보다 오래 살아야 한다.
    explicit EngineShaderHost(Allocator& allocator) noexcept;
    // 서비스에서 떼어진 뒤 파괴한다(Detach). 붙은 채 파괴하면 assert다.
    ~EngineShaderHost() noexcept;
    EngineShaderHost(const EngineShaderHost&) = delete;
    EngineShaderHost& operator=(const EngineShaderHost&) = delete;

    // 등록부와 이 객체를 호스트 서비스로 올린다. 오류: 이미 붙음 Busy, 서비스 표의 오류(그 형식이
    // 이미 등록됨 AlreadyRegistered 등 — 그때는 아무것도 올리지 않는다).
    Result<void> Attach(HostServices& services) noexcept;

    // 서비스에서 뗀다. 붙어 있지 않으면 아무 일도 하지 않는다.
    void Detach(HostServices& services) noexcept;

    bool IsAttached() const noexcept {
        return attached_;
    }

    // 셰이더 타입 등록부다. Freeze 전에는 실행 파일도 직접 등록할 수 있다.
    shader::ShaderTypeRegistry& Registry() noexcept {
        return registry_;
    }

    const shader::ShaderTypeRegistry& Registry() const noexcept {
        return registry_;
    }

    // 공유 상수 slot 표다(Docs/Design/RenderBase 9.14절 1항). 등록은 Freeze 전 로더 스레드에서 하고
    // Freeze가 함께 닫는다(늦은 등록은 ScopeClosed). 렌더러 slot 등록은 RS0이다.
    SharedConstantSlotTable& SharedConstantSlots() noexcept {
        return sharedConstantSlots_;
    }

    const SharedConstantSlotTable& SharedConstantSlots() const noexcept {
        return sharedConstantSlots_;
    }

    // 원문 디렉터리를 더한다(문자열은 복사한다). 오류: Freeze 뒤 ScopeClosed, 가상 루트가
    // 디렉터리 규칙(CheckShaderVirtualDirectory)을 어기거나 /Engine이거나(공급자가 엔진 폴더로
    // 정한다) 폴더가 비면 InvalidArgument, 같은 루트가 이미 있으면 AlreadyExists, 표가 차면
    // CapacityExceeded, 할당 실패.
    Result<void> AddSourceDirectory(StringView virtualRoot, StringView directory) noexcept;

    // 원문 디렉터리 표다(추가 순서). Freeze 뒤에만 다른 스레드에서 읽는다.
    Span<const ShaderSourceDirectory> SourceDirectories() const noexcept {
        return directories_.View();
    }

    // 등록부를 닫는다(모듈 시작 뒤·렌더 lane 시작 전, 로더 스레드). 성공은 Info 한 줄(타입 수),
    // 실패는 Error(등록부 LastFailure)와 그 오류다. 두 번째 호출은 아무 일도 하지 않는다.
    Result<void> Freeze() noexcept;

    bool IsFrozen() const noexcept {
        return registry_.IsFrozen();
    }

    // 공급자를 붙인다(공급자 모듈 Startup 또는 호스트). 오류: 이미 다른 공급자가 붙음 Busy.
    // provider는 떼기 전까지 산다.
    Result<void> AttachProvider(ShaderProvider& provider) noexcept;
    // provider가 붙어 있으면 뗀다.
    void DetachProvider(ShaderProvider& provider) noexcept;
    // 붙은 공급자다(없으면 null). 어느 스레드에서나 부를 수 있다.
    ShaderProvider* Provider() const noexcept;

    // 쿠킹 라이브러리 원천을 붙인다. 오류: 이미 다른 원천이 붙음 Busy.
    Result<void> AttachCookedLibraries(CookedShaderLibrarySource& source) noexcept;
    void DetachCookedLibraries(CookedShaderLibrarySource& source) noexcept;
    CookedShaderLibrarySource* CookedLibraries() const noexcept;

    // 엔진 셰이더 준비 진행을 받는 곳을 건다(9.12절 6항 — 시작 화면 Shaders 단계 등). 빈 값이면
    // 뗀다. 떼기가 돌아온 뒤에는 앞 받는 곳이 불리지 않는다(보고와 같은 잠금). 어느 스레드에서나
    // 부를 수 있다.
    //
    // 사용 예(호스트):
    //   host.SetPreparationProgress({&OnAdded, &OnFinished, &stepCounter});
    //   ...                                       // 렌더 lane 시작 — 공급자가 컴파일
    //   host.SetPreparationProgress({});
    void SetPreparationProgress(const ShaderPreparationProgress& progress) noexcept;

    // 공급자가 부른다(아무 스레드): 컴파일할 job 수·끝난 job 수를 받는 곳에 넘긴다. 받는 곳이
    // 없으면 아무 일도 하지 않는다. 진행은 호스트 상태가 아니므로 const다.
    void ReportPreparationAdded(uint64 jobs) const noexcept;
    void ReportPreparationFinished(uint64 jobs) const noexcept;

    // 렌더 lane이 채택한 Project 셰이더 묶음 게시다(MaterialSystem 11.6절 MDS-3 세부 —
    // EngineRenderResources가 쓰고 장면 연결이 읽는다). 게시 객체는 자기 잠금으로 스레드 안전이라
    // const 호스트에서도 고친다. 호스트 하나에 게시 하나다(렌더 장치 하나 — 장치를 둘 연 실행은
    // 마지막 게시가 이긴다).
    ProjectBundlePublication& ProjectBundles() const noexcept {
        return projectBundles_;
    }

private:
    struct DirectoryStorage {
        explicit DirectoryStorage(Allocator& allocator) noexcept
            : virtualRoot(allocator), directory(allocator) {
        }

        String virtualRoot;
        String directory;
    };

    Allocator& allocator_;
    shader::ShaderTypeRegistry registry_;
    SharedConstantSlotTable sharedConstantSlots_;
    // 문자열 저장소는 항목마다 따로 할당해 표가 커져도 directories_의 view가 그대로다.
    Array<UniquePtr<DirectoryStorage>> storage_;
    Array<ShaderSourceDirectory> directories_;
    mutable ProjectBundlePublication projectBundles_;
    mutable platform::Mutex gate_;
    ShaderProvider* provider_ = nullptr;
    CookedShaderLibrarySource* cooked_ = nullptr;
    // 준비 진행 받는 곳과 그 잠금이다(공급자 컴파일 스레드가 보고하므로 gate_와 따로 둔다).
    mutable platform::Mutex progressGate_;
    ShaderPreparationProgress preparation_;
    bool attached_ = false;
};

// backend의 엔진 셰이더 형식 id다(9.12절 2항 고정 표 — D3D12_SM6·D3D11_SM5·VULKAN_SM5·
// GLES31_PC·METAL_SM5). Android GLES31_ANDROID는 쿠킹 원천의 형식 선택과 함께 정한다.
ROCKS_RENDERBASE_API StringView EngineShaderFormat(graphics::Backend backend) noexcept;

// lane 작업이 엔진 셰이더로 하는 도우미 일의 종류다. 실패를 일마다 따로 기억한다
// (EngineRenderResources::NoteUtilityResult).
enum class EngineUtilityWork : uint8 {
    // GenerateRenderTargetMipsOnLane
    MipGeneration,
    // DrawTerrainTargetOnLane
    TerrainTarget
};

// 엔진 셰이더 집합과 내장 자원 팩이다(9.12절 2항). 렌더 lane 처리기가 멤버로 둔다.
//
// 스레드: Open·Retire는 장치 소유 스레드(렌더 lane 시작·종료 단계 또는 직접 그리는 소유
// 스레드)에서 부른다. 연 뒤의 조회는 ShaderSet·BuiltinResources 규칙을 따른다.
class ROCKS_RENDERBASE_API EngineRenderResources final {
public:
    explicit EngineRenderResources(Allocator& allocator) noexcept;
    // 남은 집합을 파괴한다(Retire하지 않는다 — 주인이 종료 단계에서 Retire한다).
    ~EngineRenderResources() noexcept;
    EngineRenderResources(const EngineRenderResources&) = delete;
    EngineRenderResources& operator=(const EngineRenderResources&) = delete;

    // 엔진 셰이더 집합을 열고 검사한 뒤 내장 자원 팩을 만든다. host와 device는 Retire까지 산다.
    // 쿠킹 원천이 붙어 있으면 SelectCookedShaderFormat(매니페스트 backend·형식 순서, 상한·장치
    // 요구)으로 고른 형식의 라이브러리를 열고, 장치 backend가 쿠킹에 없으면(NotFound) 고정 표
    // 형식(EngineShaderFormat)으로 공급자에 간다(ShaderSystem SSD16). 실패: 등록부가 Freeze되지
    // 않음 NotReady, 형식 없음·셰이더 없는 쿠킹·맞는 쿠킹 형식 없음 Unsupported, 이미 엶 Busy,
    // 공급자 없음 UnsupportedCapability, 집합 검사·공급 실패 DependencyFailed, 쿠킹 원천의 손상
    // (InvalidArgument)·읽기 오류, 팩 생성 오류(빠진 fallback 셰이더 NotFound). 실패는 Error 로그를
    // 남기고 Problem에 영어 설명을 둔다. 실패하면 만든 것을 Retire한다.
    //
    // 공급자 경로는 엔진 집합 다음에 Project 집합도 공급자로 연다(MaterialSystem 11.6절 MDS-3 세부
    // MRB10 — 실패는 Error 뒤 집합 없음, Open 실패가 아니다). 성공하면 채택 묶음을 호스트
    // ProjectBundles에 게시한다.
    // 쿠킹 원천으로 열었으면 같은 형식의 Project 라이브러리(머티리얼 셰이더 묶음 — Docs/Design/
    // Renderer 23.3절 RS0b1, RenderBase RR9)도 연다: 원천에 없으면(NotFound) Project 집합
    // 없음(Warning 한 줄 — 머티리얼은 모두 대체로 간다), 손상·읽기 오류·집합 검사 실패는 위와 같은
    // 실패다(엔진 라이브러리 손상과 같은 규칙 — 손상 쿠킹으로 실행하지 않는다).
    Result<void> Open(graphics::Device& device, const EngineShaderHost& host) noexcept;

    // 팩 → 집합 순으로 Retire한다(5.5절 종료 4단계). lease가 남지 않았으면 집합 객체도
    // 놓는다(공급자 저장소를 공급자 모듈 종료 전에 돌려준다 — 9.12절 2항). 열지 않았으면 아무 일도
    // 하지 않는다.
    void Retire(graphics::Device& device) noexcept;

    // 감시 재컴파일의 셰이더 교체를 프레임 경계에서 적용한다(Docs/Design/RenderBase 9.8절 "SH4
    // 연결", ShaderSystem 16.3절 SSD76). 주인(렌더 lane 처리기)이나 그 자원으로 연 lane 렌더러(UI·
    // 장면)가 프레임 작업 맨 앞에서 부른다(새 revision이 없으면 하는 일이 없다):
    // 공급자로 연 집합이고 공급자 revision이 지금 집합보다 크면 같은 형식의 새 집합을 열어
    // ShaderSetSlot에 Propose하고(검사 실패면 거부 — Error 로그, 그 revision은 다시 열지 않는다),
    // Project 집합도 같은 규칙으로 바꾸고 채택 묶음을 다시 게시한다(교체는 ProjectShaders()의 집합
    // epoch로 드러난다 — 다른 cache를 쓰는 장면 렌더러가 그것을 보고 자기 cache 항목을 회수한다).
    // ApplyPending이 교체하면 옛 집합의 cache 항목을 회수하고 내장 자원 팩의 셰이더 항목을 새
    // 집합에서 다시 찾는다. 교체했으면 true다 — 주인은 집합 포인터·항목 번호를 든 파이프라인 요청을
    // 다시 만든다. 쿠킹 라이브러리로 열었거나 준비 전이면 아무 일도 하지 않는다. lease가 풀린 옛
    // 집합은 이 자리에서 파괴한다. 장치 소유 스레드에서 부른다.
    bool ApplyShaderUpdates(PipelineCache* cache) noexcept;

    bool IsReady() const noexcept {
        return ready_;
    }

    // 연 집합(교체 뒤면 새 집합)이다(Ready일 때). 없으면 null이다. 다음 ApplyShaderUpdates까지
    // 유효하다.
    ShaderSet* Shaders() noexcept {
        return ready_ ? slot_.Current() : nullptr;
    }

    // 지금 집합의 공급자 revision(공급자 경로가 아니면 0)과 교체·거부 수다.
    uint64 ShaderRevision() const noexcept {
        return revision_;
    }

    uint64 ShaderSwaps() const noexcept {
        return slot_.Swaps();
    }

    uint64 ShaderRejections() const noexcept {
        return slot_.Rejections();
    }

    // 지금 Project 집합의 공급자 revision이다(쿠킹·집합 없음이면 0).
    uint64 ProjectShaderRevision() const noexcept {
        return projectRevision_;
    }

    // Project 셰이더 집합(머티리얼 묶음 — FindMaterialEntry)이다(Ready이고 Project 집합이 있을 때).
    // 없으면 null이다. 공급자 경로는 ApplyShaderUpdates가 바꿀 수 있다(다음 호출까지 유효 — 집합
    // epoch로 교체를 안다). 파이프라인 캐시 lease는
    // 엔진 집합과 같은 규칙이다(lease가 모두 풀린 뒤 파괴 — Retire 뒤 lease가 남으면 다음
    // Open·파괴자가 회수 대기 목록에서 놓는다).
    ShaderSet* ProjectShaders() noexcept {
        return ready_ ? projectSlot_.Current() : nullptr;
    }

    BuiltinResources& Builtins() noexcept {
        return builtins_;
    }

    const BuiltinResources& Builtins() const noexcept {
        return builtins_;
    }

    // 렌더러 밖의 lane 작업이 엔진 셰이더로 만든 파이프라인을 두는 캐시다(처음 부를 때 만든다).
    // Shaders()와 수명이 같다: 셰이더를 바꾸거나 Retire하면 비운다. 장치 소유 스레드에서 부른다.
    // 오류: 준비 전 NotReady, 할당 실패.
    Result<PipelineCache*> UtilityPipelines() noexcept;

    // 이 자원의 셰이더로 그리는 캐시들이 파이프라인을 미리 만들 때 쓰는 컴파일러다(처음 부를 때
    // 만든다, Docs/Design/PipelinePrewarm 5.3절). 이것을 받은 캐시는 Retire보다 먼저 사라져야 한다.
    // 장치 소유 스레드에서 부른다. 오류: 준비 전 NotReady, 할당 실패.
    Result<PipelineCompiler*> Compiler() noexcept;

    // 이 자원의 셰이더로 파이프라인을 만든 기록이다(Docs/Design/PipelinePrewarm 4장). 연 집합에
    // 걸려 있으므로 그 집합으로 만드는 파이프라인은 모두 여기에 남는다. Retire가 합계를 로그에 적고
    // 비운다.
    PipelineCreationLog& PipelineLog() noexcept {
        return pipelineLog_;
    }

    const PipelineCreationLog& PipelineLog() const noexcept {
        return pipelineLog_;
    }

    // target에 한 work의 결과를 적는다. 그 대상에 한 같은 일의 지난번과 다른 실패면 true다 — 부른
    // 쪽이 그때만 로그를 남겨, 매 프레임 같은 까닭으로 실패하는 작업이 로그를 채우지 않는다. 다른
    // 대상이나 다른 일의 성공은 상관없다. 셰이더를 바꾸면 모두 잊는다. 실패는 최근의
    // UtilityFailureLimit개만 기억한다.
    bool NoteUtilityResult(EngineUtilityWork work, RenderHandle target, ErrorCode error) noexcept;
    static constexpr usize UtilityFailureLimit = 64;

    // Open이 쓴 호스트의 공급자다(Retire 뒤·없으면 null — 머티리얼 묶음 공급 상태, MDS-3 세부).
    ShaderProvider* Provider() const noexcept {
        return host_ != nullptr ? host_->Provider() : nullptr;
    }

    // 집합을 쿠킹 원천으로 열었는가(아니면 공급자).
    bool OpenedFromCookedLibrary() const noexcept {
        return cooked_;
    }

    // 연 집합의 셰이더 형식 id다(마지막 Open이 고른 형식 — 없으면 빈 값).
    StringView FormatId() const noexcept {
        return StringView(format_);
    }

    // 마지막 실패의 영어 설명이다(없으면 빈 문자열).
    StringView Problem() const noexcept {
        return StringView(problem_);
    }

private:
    Result<void> Fail(ErrorCode error, StringView format, const char* stage,
                      StringView detail) noexcept;
    // 채택 Project 집합의 묶음 id를 호스트 게시에 올린다(실패는 Error 뒤 게시 None).
    void PublishProjectBundles() noexcept;

    Allocator& allocator_;
    // 집합이 가리키므로 집합 자리보다 먼저 선언한다.
    PipelineCreationLog pipelineLog_;
    // 집합 교체 자리다(9.8절 — 첫 집합은 Install, 교체는 Propose·ApplyPending).
    ShaderSetSlot slot_;
    // Project 셰이더 집합 자리다(쿠킹은 교체 없음, 공급자 경로는 엔진과 같은 Propose·ApplyPending
    // 교체 — lease가 풀린 뒤에만 파괴한다).
    ShaderSetSlot projectSlot_;
    BuiltinResources builtins_;
    // 캐시가 쓰므로 캐시보다 먼저 선언한다.
    UniquePtr<PipelineCompiler> compiler_;
    UniquePtr<PipelineCache> utilityPipelines_;
    // 도우미 작업의 실패다(오래된 것이 앞).
    struct UtilityFailure {
        EngineUtilityWork work = EngineUtilityWork::MipGeneration;
        RenderHandle target;
        ErrorCode error = ErrorCode::None;
    };
    Array<UtilityFailure> utilityFailures_;
    // Open이 쓴 호스트(공급자 조회)와 revision: 지금 집합, 마지막으로 열어 본 revision.
    const EngineShaderHost* host_ = nullptr;
    graphics::Device* device_ = nullptr;
    uint64 revision_ = 0;
    uint64 attemptedRevision_ = 0;
    uint64 pendingRevision_ = 0;
    // Project 집합의 같은 값이다(공급자 경로).
    uint64 projectRevision_ = 0;
    uint64 projectAttemptedRevision_ = 0;
    uint64 projectPendingRevision_ = 0;
    char problem_[512] = {};
    // 집합 desc가 가리키는 형식 id 저장소다(집합보다 오래 산다).
    char format_[shader::MaxShaderFormatIdBytes] = {};
    bool ready_ = false;
    bool cooked_ = false;
};

} // namespace rocks::render

ROCKS_DECLARE_HOST_SERVICE(rocks::render::EngineShaderHost, ROCKS_RENDERBASE_API)
