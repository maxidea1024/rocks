#include <RenderBase/EngineShaderHost.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderBase/CookedShaderFormat.h>
#include <RenderBase/PipelineCache.h>
#include <ModuleLoader/HostServices.h>
#include <ShaderCore/ShaderVirtualPath.h>
#include <stdio.h>
#include <string.h>

// 엔진 호스트의 셰이더 연결(Docs/Design/RenderBase 9.12절 RR11)이다. 규칙은 공개 헤더 주석을
// 따른다.
namespace rocks::render {

namespace {

constexpr LogCategory LogEngineShaderHost{"RenderBase"};
// 공급자가 형식마다 처음 만든 라이브러리의 revision이다(ShaderProvider::LibraryRevision 계약 —
// "1부터", 감시 재컴파일은 첫 라이브러리 뒤부터).
constexpr uint64 FirstProvidedShaderLibraryRevision = 1;

} // namespace

EngineShaderHost::EngineShaderHost(Allocator& allocator) noexcept
    : allocator_(allocator), registry_(allocator), storage_(allocator), directories_(allocator),
      projectBundles_(allocator) {
}

EngineShaderHost::~EngineShaderHost() noexcept {
    ROCKS_ASSERT(!attached_);
}

Result<void> EngineShaderHost::Attach(HostServices& services) noexcept {
    if (attached_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto registered = services.Register(registry_); !registered) {
        return registered;
    }

    if (auto registered = services.Register(*this); !registered) {
        (void)services.Unregister(registry_);
        return registered;
    }

    attached_ = true;
    return Result<void>::Success();
}

void EngineShaderHost::Detach(HostServices& services) noexcept {
    if (!attached_) {
        return;
    }

    (void)services.Unregister(*this);
    (void)services.Unregister(registry_);
    attached_ = false;
}

Result<void> EngineShaderHost::AddSourceDirectory(StringView virtualRoot,
                                                  StringView directory) noexcept {
    if (registry_.IsFrozen()) {
        return Result<void>::Failure(ErrorCode::ScopeClosed);
    }

    if (!shader::CheckShaderVirtualDirectory(virtualRoot) || directory.IsEmpty() ||
        EqualsIgnoringAsciiCase(virtualRoot, StringView(shader::EngineShaderVirtualRoot))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const ShaderSourceDirectory& existing : directories_) {
        if (EqualsIgnoringAsciiCase(existing.virtualRoot, virtualRoot)) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    if (directories_.Size() >= MaxShaderSourceDirectories) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto created = UniquePtr<DirectoryStorage>::TryMake(allocator_, allocator_);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    DirectoryStorage& entry = *created.Value();
    if (auto assigned = entry.virtualRoot.TryAssign(virtualRoot); !assigned) {
        return assigned;
    }

    if (auto assigned = entry.directory.TryAssign(directory); !assigned) {
        return assigned;
    }

    if (auto reserved = storage_.TryReserve(storage_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = directories_.TryReserve(directories_.Size() + 1); !reserved) {
        return reserved;
    }

    const ShaderSourceDirectory view{entry.virtualRoot.View(), entry.directory.View()};
    (void)storage_.TryPushBack(Move(created.Value()));
    (void)directories_.TryPushBack(view);
    return Result<void>::Success();
}

Result<void> EngineShaderHost::Freeze() noexcept {
    if (registry_.IsFrozen()) {
        return Result<void>::Success();
    }

    if (auto frozen = registry_.Freeze(); !frozen) {
        const shader::ShaderTypeRegistrationFailure& failure = registry_.LastFailure();
        Log::Error(LogEngineShaderHost,
                   "Engine shader types could not be frozen ({Error}): {Type}: {Reason}",
                   ErrorCodeName(frozen.Error()), StringView(failure.typeName),
                   StringView(failure.reason));
        return frozen;
    }

    sharedConstantSlots_.Freeze();
    Log::Info(LogEngineShaderHost,
              "Engine shader types are frozen: {Types} shader types, {VertexInputs} vertex input "
              "types",
              static_cast<uint64>(registry_.Types().Size()),
              static_cast<uint64>(registry_.VertexInputTypes().Size()));
    return Result<void>::Success();
}

Result<void> EngineShaderHost::AttachProvider(ShaderProvider& provider) noexcept {
    platform::LockGuard lock(gate_);
    if (provider_ != nullptr && provider_ != &provider) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    provider_ = &provider;
    return Result<void>::Success();
}

void EngineShaderHost::DetachProvider(ShaderProvider& provider) noexcept {
    platform::LockGuard lock(gate_);
    if (provider_ == &provider) {
        provider_ = nullptr;
    }
}

ShaderProvider* EngineShaderHost::Provider() const noexcept {
    platform::LockGuard lock(gate_);
    return provider_;
}

Result<void> EngineShaderHost::AttachCookedLibraries(CookedShaderLibrarySource& source) noexcept {
    platform::LockGuard lock(gate_);
    if (cooked_ != nullptr && cooked_ != &source) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    cooked_ = &source;
    return Result<void>::Success();
}

void EngineShaderHost::DetachCookedLibraries(CookedShaderLibrarySource& source) noexcept {
    platform::LockGuard lock(gate_);
    if (cooked_ == &source) {
        cooked_ = nullptr;
    }
}

CookedShaderLibrarySource* EngineShaderHost::CookedLibraries() const noexcept {
    platform::LockGuard lock(gate_);
    return cooked_;
}

void EngineShaderHost::SetPreparationProgress(const ShaderPreparationProgress& progress) noexcept {
    platform::LockGuard lock(progressGate_);
    preparation_ = progress;
}

void EngineShaderHost::ReportPreparationAdded(uint64 jobs) const noexcept {
    platform::LockGuard lock(progressGate_);
    if (preparation_.added != nullptr && jobs != 0) {
        preparation_.added(preparation_.context, jobs);
    }
}

void EngineShaderHost::ReportPreparationFinished(uint64 jobs) const noexcept {
    platform::LockGuard lock(progressGate_);
    if (preparation_.finished != nullptr && jobs != 0) {
        preparation_.finished(preparation_.context, jobs);
    }
}

StringView EngineShaderFormat(graphics::Backend backend) noexcept {
    switch (backend) {
    case graphics::Backend::D3D12:
        return "D3D12_SM6";
    case graphics::Backend::D3D11:
        return "D3D11_SM5";
    case graphics::Backend::Vulkan:
        return "VULKAN_SM5";
    case graphics::Backend::OpenGL:
        // Windows 미리보기 형식이다. Android GLES31_ANDROID는 쿠킹 원천의 형식 선택과 함께다(9.12절
        // 한계 — Android에는 공급자가 없다).
        return "GLES31_PC";
    case graphics::Backend::Metal:
        return "METAL_SM5";
    }

    return StringView();
}

EngineRenderResources::EngineRenderResources(Allocator& allocator) noexcept
    : allocator_(allocator), slot_(allocator), projectSlot_(allocator),
      utilityFailures_(allocator) {
}

EngineRenderResources::~EngineRenderResources() noexcept {
    // 파이프라인이 셰이더 집합을 빌리므로 먼저 놓는다(보통은 Retire가 이미 비웠다).
    utilityPipelines_.Reset();
    compiler_.Reset();
    projectSlot_.Abandon();
    slot_.Abandon();
}

Result<void> EngineRenderResources::Fail(ErrorCode error, StringView format, const char* stage,
                                         StringView detail) noexcept {
    snprintf(problem_, sizeof(problem_), "%s: %.*s", stage, static_cast<int>(detail.ByteCount()),
             detail.Data());
    Log::Error(LogEngineShaderHost, "Engine render resources ({Format}) could not open: {Problem}",
               format, StringView(problem_));
    return Result<void>::Failure(error);
}

Result<void> EngineRenderResources::Open(graphics::Device& device,
                                         const EngineShaderHost& host) noexcept {
    if (ready_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 앞서 Retire한 집합 가운데 lease가 풀린 것은 여기서 부순다.
    (void)slot_.CollectRetired();
    (void)projectSlot_.CollectRetired();
    problem_[0] = '\0';
    format_[0] = '\0';
    cooked_ = false;
    StringView format = EngineShaderFormat(device.Info().backend);
    if (!host.IsFrozen()) {
        return Fail(ErrorCode::NotReady, format, "shader type registry",
                    "the registry is not frozen (freeze it after the modules start and before "
                    "the render lane starts)");
    }

    // 쿠킹 원천이 있으면 매니페스트 순서로 장치 형식을 고른다(ShaderSystem SSD15·SSD47). 장치
    // backend가 쿠킹에 없을 때(NotFound)만 고정 표 형식으로 공급자에 간다(SSD16).
    CookedShaderFormatChoice choice(allocator_);
    bool opened = false;
    if (CookedShaderLibrarySource* source = host.CookedLibraries()) {
        auto selected =
            SelectCookedShaderFormat(*source, device, shader::ShaderLibraryKind::Engine, choice);
        if (selected) {
            format = choice.FormatId();
            opened = true;
        } else if (selected.Error() != ErrorCode::NotFound) {
            return Fail(selected.Error(), format, "cooked shader library", choice.Problem());
        }
    }

    if (format.IsEmpty()) {
        return Fail(ErrorCode::Unsupported, format, "shader format",
                    "the device backend has no engine shader format");
    }

    memcpy(format_, format.Data(), format.ByteCount());
    format_[format.ByteCount()] = '\0';
    ShaderSetDesc desc;
    desc.allocator = &allocator_;
    desc.device = &device;
    desc.registry = &host.Registry();
    desc.library = shader::ShaderLibraryKind::Engine;
    desc.formatId = StringView(format_);
    desc.pipelineLog = &pipelineLog_;
    auto created = UniquePtr<ShaderSet>::TryMake(allocator_, desc);
    if (!created) {
        return Fail(created.Error(), format, "engine shader set", "out of memory");
    }

    UniquePtr<ShaderSet> owned = Move(created.Value());
    ShaderSet& set = *owned;
    if (opened) {
        (void)set.OpenCooked(Move(choice.bytes));
        cooked_ = true;
    }

    // 공급자 revision은 열기 전에 읽는다(그 사이 오른 revision은 다음 ApplyShaderUpdates가 연다).
    ShaderProvider* provider = host.Provider();
    const uint64 revision =
        !opened && provider != nullptr ? provider->LibraryRevision(format, desc.library) : 0;
    if (!opened) {
        (void)set.OpenFromProvider(provider);
    }

    const ShaderSetState state = set.WaitUntilSettled();
    if (state != ShaderSetState::Ready) {
        char detail[384];
        const StringView problemDetail = set.ProblemDetail();
        snprintf(detail, sizeof(detail), "%s (%.*s)", ShaderSetProblemName(set.Problem()),
                 static_cast<int>(problemDetail.ByteCount()), problemDetail.Data());
        const ErrorCode error = set.Problem() == ShaderSetProblem::NoProvider
                                    ? ErrorCode::UnsupportedCapability
                                    : ErrorCode::DependencyFailed;
        set.Retire();
        return Fail(error, format, "engine shader set", StringView(detail));
    }

    // Project 라이브러리(머티리얼 셰이더 묶음 — Renderer 23.3절 RS0b1): 쿠킹으로 열었을 때만,
    // 없으면 집합 없음.
    if (opened) {
        Array<uint8> projectBytes(allocator_);
        auto read = host.CookedLibraries()->ReadLibrary(format, shader::ShaderLibraryKind::Project,
                                                        projectBytes);
        if (!read && read.Error() != ErrorCode::NotFound) {
            set.Retire();
            return Fail(read.Error(), format, "project shader library",
                        host.CookedLibraries()->Problem());
        }

        if (!read) {
            Log::Warning(LogEngineShaderHost,
                         "The cooked content has no Project shader library for {Format}; every "
                         "material falls back to the engine default material",
                         format);
        } else {
            ShaderSetDesc projectDesc = desc;
            projectDesc.library = shader::ShaderLibraryKind::Project;
            auto project = UniquePtr<ShaderSet>::TryMake(allocator_, projectDesc);
            if (!project) {
                set.Retire();
                return Fail(project.Error(), format, "project shader set", "out of memory");
            }

            (void)project.Value()->OpenCooked(Move(projectBytes));
            if (project.Value()->WaitUntilSettled() != ShaderSetState::Ready) {
                char detail[384];
                const StringView problemDetail = project.Value()->ProblemDetail();
                snprintf(detail, sizeof(detail), "%s (%.*s)",
                         ShaderSetProblemName(project.Value()->Problem()),
                         static_cast<int>(problemDetail.ByteCount()), problemDetail.Data());
                project.Value()->Retire();
                set.Retire();
                return Fail(ErrorCode::DependencyFailed, format, "project shader set",
                            StringView(detail));
            }

            if (auto installed = projectSlot_.Install(Move(project.Value())); !installed) {
                set.Retire();
                return Fail(installed.Error(), format, "project shader set",
                            "the project shader set slot is busy");
            }
        }
    }

    // 공급자 경로의 Project 집합(머티리얼 묶음 — MaterialSystem 11.6절 MDS-3 세부 MRB10): 첫 요청은
    // 빈 묶음 라이브러리다(MDS5). 실패는 Open 실패가 아니다 — Error 한 줄 뒤 집합 없이 열고 다음
    // revision을 ApplyShaderUpdates가 연다(그동안 머티리얼은 영역 기본 머티리얼).
    uint64 projectRevision = 0;
    if (!opened) {
        projectRevision = provider->LibraryRevision(format, shader::ShaderLibraryKind::Project);
        ShaderSetDesc projectDesc = desc;
        projectDesc.library = shader::ShaderLibraryKind::Project;
        auto project = UniquePtr<ShaderSet>::TryMake(allocator_, projectDesc);
        if (!project) {
            Log::Error(LogEngineShaderHost,
                       "Project shaders ({Format}) could not be opened: out of memory; materials "
                       "draw with the engine default material until a later revision",
                       format);
        } else {
            (void)project.Value()->OpenFromProvider(provider);
            if (project.Value()->WaitUntilSettled() != ShaderSetState::Ready) {
                const StringView problemDetail = project.Value()->ProblemDetail();
                Log::Error(LogEngineShaderHost,
                           "Project shaders ({Format}) could not be provided: {Problem} "
                           "({Detail}); materials draw with the engine default material until a "
                           "later revision",
                           format, StringView(ShaderSetProblemName(project.Value()->Problem())),
                           problemDetail);
                project.Value()->Retire();
            } else if (auto installed = projectSlot_.Install(Move(project.Value())); !installed) {
                set.Retire();
                return Fail(installed.Error(), format, "project shader set",
                            "the project shader set slot is busy");
            }
        }
    }

    if (auto built = builtins_.Create(device, set); !built) {
        (void)projectSlot_.Shutdown(nullptr);

        set.Retire();
        return Fail(built.Error(), format, "builtin resources",
                    StringView(builtins_.LastFailure()));
    }

    if (auto installed = slot_.Install(Move(owned)); !installed) {
        builtins_.Retire(device);
        (void)projectSlot_.Shutdown(nullptr);
        set.Retire();
        return Fail(installed.Error(), format, "engine shader set", "the shader set slot is busy");
    }

    host_ = &host;
    device_ = &device;
    // 열기 전에 0(아직 안 만듦)을 읽었으면 연 집합이 곧 처음 만든 revision이다. 그대로 두면 첫
    // ApplyShaderUpdates가 같은 내용(0 job 빌드)을 다시 열어 교체한다(Renderer 23.10절 RS0b6).
    // Project 집합은 열렸을 때만이다(첫 공급이 실패하면 첫 성공 revision을 다음 교체가 연다).
    const uint64 openedRevision =
        !opened && revision == 0 ? FirstProvidedShaderLibraryRevision : revision;
    const uint64 openedProjectRevision =
        !opened && projectRevision == 0 && projectSlot_.Current() != nullptr
            ? FirstProvidedShaderLibraryRevision
            : projectRevision;
    revision_ = openedRevision;
    attemptedRevision_ = openedRevision;
    pendingRevision_ = openedRevision;
    projectRevision_ = openedProjectRevision;
    projectAttemptedRevision_ = openedProjectRevision;
    projectPendingRevision_ = openedProjectRevision;
    ready_ = true;
    PublishProjectBundles();
    return Result<void>::Success();
}

bool EngineRenderResources::ApplyShaderUpdates(PipelineCache* cache) noexcept {
    if (!ready_ || cooked_ || host_ == nullptr) {
        return false;
    }

    // 1. 공급자가 새 라이브러리를 만들었으면 새 집합을 열어 후보로 둔다.
    ShaderProvider* provider = host_->Provider();
    const StringView format(format_);
    const uint64 latest = provider != nullptr
                              ? provider->LibraryRevision(format, shader::ShaderLibraryKind::Engine)
                              : 0;
    if (latest > attemptedRevision_) {
        attemptedRevision_ = latest;
        ShaderSetDesc desc;
        desc.allocator = &allocator_;
        desc.device = device_;
        desc.registry = &host_->Registry();
        desc.library = shader::ShaderLibraryKind::Engine;
        desc.formatId = format;
        desc.pipelineLog = &pipelineLog_;
        auto candidate = UniquePtr<ShaderSet>::TryMake(allocator_, desc);
        if (!candidate) {
            Log::Error(LogEngineShaderHost,
                       "Engine shaders ({Format}) revision {Revision} could not be opened: out of "
                       "memory; the current shader set stays",
                       format, latest);
        } else {
            (void)candidate.Value()->OpenFromProvider(provider);
            if (auto proposed = slot_.Propose(Move(candidate.Value())); !proposed) {
                Log::Error(LogEngineShaderHost,
                           "Engine shaders ({Format}) revision {Revision} were rejected; the "
                           "current shader set stays: {Reason}",
                           format, latest, slot_.LastRejection());
            } else {
                pendingRevision_ = latest;
            }
        }
    }

    // 2. 프레임 경계의 교체(옛 집합 cache 항목 회수·Retire)와 팩의 셰이더 항목 다시 찾기.
    const uint64 rejections = slot_.Rejections();
    const ShaderSet* previous = slot_.Current();
    const bool swapped = slot_.ApplyPending(cache);
    if (swapped) {
        // 옛 집합은 slot_의 회수 대기 목록에 아직 살아 있다.
        if (utilityPipelines_ && previous != nullptr) {
            utilityPipelines_->ReplaceSet(*previous, *slot_.Current());
        }

        utilityFailures_.Clear();
        revision_ = pendingRevision_;
        if (auto adopted = builtins_.AdoptShaders(*slot_.Current()); !adopted) {
            Log::Error(LogEngineShaderHost,
                       "Engine shaders ({Format}) swapped to revision {Revision} but the builtin "
                       "resources lost a shader: {Shader}",
                       format, revision_, StringView(builtins_.LastFailure()));
        } else {
            Log::Info(LogEngineShaderHost,
                      "Engine shaders ({Format}) swapped to revision {Revision}", format,
                      revision_);
        }
    } else if (slot_.Rejections() != rejections) {
        Log::Error(LogEngineShaderHost,
                   "Engine shaders ({Format}) revision {Revision} failed their checks; the current "
                   "shader set stays: {Reason}",
                   format, pendingRevision_, slot_.LastRejection());
    }

    // 3. 공급자 Project 집합(MaterialSystem 11.6절 MDS-3 세부 MRB10)도 같은 규칙이다. 처음 연
    // 공급이 실패해 현재가 없으면 Ready 후보가 그대로 현재가 된다. 교체하면 채택 묶음을 다시
    // 게시한다.
    const uint64 latestProject =
        provider != nullptr ? provider->LibraryRevision(format, shader::ShaderLibraryKind::Project)
                            : 0;
    if (latestProject > projectAttemptedRevision_) {
        projectAttemptedRevision_ = latestProject;
        ShaderSetDesc desc;
        desc.allocator = &allocator_;
        desc.device = device_;
        desc.registry = &host_->Registry();
        desc.library = shader::ShaderLibraryKind::Project;
        desc.formatId = format;
        desc.pipelineLog = &pipelineLog_;
        auto candidate = UniquePtr<ShaderSet>::TryMake(allocator_, desc);
        if (!candidate) {
            Log::Error(LogEngineShaderHost,
                       "Project shaders ({Format}) revision {Revision} could not be opened: out of "
                       "memory; the current project shader set stays",
                       format, latestProject);
        } else {
            (void)candidate.Value()->OpenFromProvider(provider);
            if (auto proposed = projectSlot_.Propose(Move(candidate.Value())); !proposed) {
                Log::Error(LogEngineShaderHost,
                           "Project shaders ({Format}) revision {Revision} were rejected; the "
                           "current project shader set stays: {Reason}",
                           format, latestProject, projectSlot_.LastRejection());
            } else {
                projectPendingRevision_ = latestProject;
            }
        }
    }

    const uint64 projectRejections = projectSlot_.Rejections();
    if (projectSlot_.ApplyPending(cache)) {
        projectRevision_ = projectPendingRevision_;
        Log::Info(LogEngineShaderHost, "Project shaders ({Format}) swapped to revision {Revision}",
                  format, projectRevision_);
        PublishProjectBundles();
    } else if (projectSlot_.Rejections() != projectRejections) {
        Log::Error(LogEngineShaderHost,
                   "Project shaders ({Format}) revision {Revision} failed their checks; the "
                   "current project shader set stays: {Reason}",
                   format, projectPendingRevision_, projectSlot_.LastRejection());
    }

    (void)projectSlot_.CollectRetired();
    (void)slot_.CollectRetired();
    return swapped;
}

Result<PipelineCache*> EngineRenderResources::UtilityPipelines() noexcept {
    if (!ready_) {
        return Result<PipelineCache*>::Failure(ErrorCode::NotReady);
    }

    if (!utilityPipelines_) {
        auto compiler = Compiler();
        if (!compiler) {
            return Result<PipelineCache*>::Failure(compiler.Error());
        }

        auto made =
            UniquePtr<PipelineCache>::TryMake(allocator_, allocator_, *device_, compiler.Value());
        if (!made) {
            return Result<PipelineCache*>::Failure(made.Error());
        }

        utilityPipelines_ = Move(made.Value());
    }

    return Result<PipelineCache*>::Success(utilityPipelines_.Get());
}

Result<PipelineCompiler*> EngineRenderResources::Compiler() noexcept {
    if (!ready_) {
        return Result<PipelineCompiler*>::Failure(ErrorCode::NotReady);
    }

    if (!compiler_) {
        auto made = UniquePtr<PipelineCompiler>::TryMake(allocator_, allocator_, *device_);
        if (!made) {
            return Result<PipelineCompiler*>::Failure(made.Error());
        }

        compiler_ = Move(made.Value());
    }

    return Result<PipelineCompiler*>::Success(compiler_.Get());
}

bool EngineRenderResources::NoteUtilityResult(EngineUtilityWork work, RenderHandle target,
                                              ErrorCode error) noexcept {
    for (usize index = 0; index < utilityFailures_.Size(); ++index) {
        UtilityFailure& known = utilityFailures_[index];
        if (known.work != work || !(known.target == target)) {
            continue;
        }

        if (error == ErrorCode::None) {
            (void)utilityFailures_.TryRemoveAt(index);
            return false;
        }

        const bool changed = known.error != error;
        known.error = error;
        return changed;
    }

    if (error == ErrorCode::None) {
        return false;
    }

    if (utilityFailures_.Size() >= UtilityFailureLimit) {
        (void)utilityFailures_.TryRemoveAt(0);
    }

    // 적지 못하면 다음에 한 번 더 알릴 뿐이다.
    (void)utilityFailures_.TryPushBack(UtilityFailure{work, target, error});
    return true;
}

void EngineRenderResources::PublishProjectBundles() noexcept {
    if (host_ == nullptr) {
        return;
    }

    // 채택 Project 집합의 묶음 id(항목 키 순이라 오름차순 — 엔진 묶음 0은 뺀다)다.
    Array<uint64> bundles(allocator_);
    bool listed = true;
    if (ShaderSet* project = projectSlot_.Current()) {
        const uint32 count = project->EntryCount();
        for (uint32 index = 0; listed && index < count; ++index) {
            const uint64 bundle = project->Entry(index)->key.bundleId;
            if (bundle != 0 && (bundles.IsEmpty() || bundles[bundles.Size() - 1] != bundle)) {
                listed = bundles.TryPushBack(bundle).IsOk();
            }
        }
    }

    const ProjectBundleSource source =
        cooked_ ? ProjectBundleSource::Cooked : ProjectBundleSource::Provider;
    auto published =
        listed ? host_->ProjectBundles().Publish(source, StringView(format_), bundles.View())
               : Result<void>::Failure(ErrorCode::OutOfMemory);
    if (!published) {
        host_->ProjectBundles().Clear();
        Log::Error(LogEngineShaderHost,
                   "Project shader bundles ({Format}) could not be published: {Error}; scene "
                   "connections that wait for them keep waiting",
                   StringView(format_), ErrorCodeName(published.Error()));
    }
}

void EngineRenderResources::Retire(graphics::Device& device) noexcept {
    if (slot_.Current() == nullptr && slot_.RetiredCount() == 0) {
        return;
    }

    if (utilityPipelines_) {
        utilityPipelines_->Clear();
        utilityPipelines_.Reset();
    }

    // 기다리던 요청과 만드는 중이던 것이 집합과 기록을 쓰므로, 합계를 적고 집합을 놓기 전에 거둔다.
    compiler_.Reset();
    utilityFailures_.Clear();
    pipelineLog_.ReportTotals();
    pipelineLog_.Clear();
    builtins_.Retire(device);
    // Project 집합도 같은 규칙이다(lease가 남으면 다음 Open·파괴자에 맡긴다).
    (void)projectSlot_.Shutdown(nullptr);
    ready_ = false;
    // 채택 묶음 게시를 거둔다(장면 연결은 다음 Open까지 기다리거나 지금 규칙이다).
    if (host_ != nullptr) {
        host_->ProjectBundles().Clear();
    }

    host_ = nullptr;
    device_ = nullptr;
    projectRevision_ = 0;
    // 집합은 공급자가 만든 저장소를 붙잡으므로 lane 종료 단계 안에서 놓는다(엔진 묶음의 공급자
    // 모듈이 엔진 종료 끝에서 내려가기 전 — Docs/Design/RenderBase 9.12절 2항). lease가 남았으면
    // (Busy) 다음 Open이나 파괴자에 맡긴다. 파이프라인 캐시 lease는 주인이 먼저 비운다.
    (void)slot_.Shutdown(nullptr);
}

} // namespace rocks::render

ROCKS_DEFINE_HOST_SERVICE(rocks::render::EngineShaderHost)
