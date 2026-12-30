#include <ShaderCompiler/ShaderLibraryReloader.h>

#include <Core/Containers/HashMap.h>
#include <Core/Move.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>
#include <Platform/Memory.h>
#include <ShaderCore/ShaderLibrary.h>
#include <stdio.h>

// 개발 실행의 형식 라이브러리와 다시 만들기(Docs/Design/ShaderSystem 16.3절 SSD69–SSD71)다. 규칙은
// 공개 헤더 주석을 따른다.
namespace rocks::shader {

namespace library_reloader_detail {

// 형식 정의 디렉터리 경로 버퍼 byte 수다(LoadShaderFormatSnapshot이 NUL 종료 경로를 받는다).
constexpr usize FormatDirectoryBytes = 1024;

// 만든 형식 하나다(snapshot은 관리자 job이 가리키므로 옮기지 않는다 — UniquePtr로 둔다).
struct BuiltFormat {
    explicit BuiltFormat(Allocator& allocator) noexcept
        : snapshot(allocator), bytes(allocator), bundles(allocator), ready(allocator) {
    }

    ShaderFormatSnapshot snapshot;
    Array<uint8> bytes;
    uint64 revision = 0;
    // 받아들인 머티리얼 묶음(소유 사본 — 원문 변경 Reload가 다시 쓴다)과 그 묶음 id다.
    Array<DevelopmentMaterialBundle> bundles;
    Array<uint64> ready;
};

// 묶음 빼기 한 번의 판정이다.
struct DropDecision {
    // 빼면 다시 묶을 수 있다(머티리얼 실패뿐이다).
    bool recoverable = false;
    Array<ShaderDroppedBundle> drops;

    explicit DropDecision(Allocator& allocator) noexcept : drops(allocator) {
    }
};

ShaderDroppedBundle* FindDrop(Array<ShaderDroppedBundle>& drops, uint64 bundleId) noexcept {
    for (ShaderDroppedBundle& drop : drops) {
        if (drop.bundleId == bundleId) {
            return &drop;
        }
    }

    return nullptr;
}

// from의 뺀 묶음을 into 끝으로 옮긴다(이미 있는 묶음은 버린다).
Result<void> MoveDrops(Array<ShaderDroppedBundle>& from,
                       Array<ShaderDroppedBundle>& into) noexcept {
    for (ShaderDroppedBundle& drop : from) {
        if (FindDrop(into, drop.bundleId) != nullptr) {
            continue;
        }

        if (auto pushed = into.TryPushBack(Move(drop)); !pushed) {
            return pushed;
        }
    }

    from.Clear();
    return Result<void>::Success();
}

// failure의 진단을 drop에 합친다.
Result<void> AddDiagnostics(const ShaderLibraryCookJobFailure& failure,
                            ShaderDroppedBundle& drop) noexcept {
    Array<ShaderDiagnostic> parsed(drop.diagnostics.GetAllocator());
    if (auto read = ParseShaderDiagnostics(failure.diagnostics.View(), parsed); !read) {
        return read;
    }

    return MergeShaderDiagnostics(drop.diagnostics, parsed);
}

ShaderBundleDropReason ReasonOf(ShaderLibraryBundleProblemKind kind) noexcept {
    switch (kind) {
    case ShaderLibraryBundleProblemKind::Collision:
        return ShaderBundleDropReason::Collision;
    case ShaderLibraryBundleProblemKind::Inconsistent:
        return ShaderBundleDropReason::Inconsistent;
    case ShaderLibraryBundleProblemKind::UnknownVertexInput:
        return ShaderBundleDropReason::UnknownVertexInput;
    }

    return ShaderBundleDropReason::Inconsistent;
}

// 실패한 컴파일에서 뺄 묶음을 정한다: 정규화 문제(BundleFailed)면 그 묶음들, job
// 실패(DependencyFailed) 면 모든 실패 job이 머티리얼 job일 때 그 묶음들이다. 엔진 job이 하나라도
// 실패했거나 다른 오류면 되살릴 수 없다.
Result<void> DecideDrops(const Result<void>& compiled, const ShaderLibraryCookReport& report,
                         DropDecision& decision) noexcept {
    decision.recoverable = false;
    decision.drops.Clear();
    const bool bundleFailed = !report.formats.IsEmpty() &&
                              report.formats[0].outcome == ShaderLibraryCookOutcome::BundleFailed;
    if (bundleFailed) {
        for (const ShaderLibraryBundleProblem& problem : report.bundleProblems) {
            if (problem.bundleId == EngineShaderBundleId ||
                FindDrop(decision.drops, problem.bundleId) != nullptr) {
                continue;
            }

            ShaderDroppedBundle drop(decision.drops.GetAllocator());
            drop.bundleId = problem.bundleId;
            drop.asset = problem.asset;
            drop.reason = ReasonOf(problem.kind);
            if (auto pushed = decision.drops.TryPushBack(Move(drop)); !pushed) {
                return pushed;
            }
        }

        decision.recoverable = !decision.drops.IsEmpty();
        return Result<void>::Success();
    }

    if (compiled.Error() != ErrorCode::DependencyFailed || report.failures.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const ShaderLibraryCookJobFailure& failure : report.failures) {
        if (failure.bundleId == EngineShaderBundleId) {
            decision.drops.Clear();
            return Result<void>::Success();
        }

        ShaderDroppedBundle* drop = FindDrop(decision.drops, failure.bundleId);
        if (drop == nullptr) {
            auto added = decision.drops.TryEmplaceBack(decision.drops.GetAllocator());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            drop = added.Value();
            drop->bundleId = failure.bundleId;
            drop->asset = failure.asset;
            drop->reason = ShaderBundleDropReason::JobFailed;
        }

        if (auto described = AddDiagnostics(failure, *drop); !described) {
            return described;
        }
    }

    decision.recoverable = true;
    return Result<void>::Success();
}

// 한 묶음 컴파일의 결과다(뺀 묶음과 실패 진단을 모은다).
struct BundleCompile {
    explicit BundleCompile(Allocator& allocator) noexcept
        : bytes(allocator), accepted(allocator), dropped(allocator), compiled(allocator),
          diagnostics(allocator), failedType(allocator) {
    }

    Array<uint8> bytes;
    // 받아들인 묶음(빌린 값 — 입력이 사는 동안)이다.
    Array<MaterialShaderBundle> accepted;
    Array<ShaderDroppedBundle> dropped;
    // 받아들인 묶음의 셰이더 수다.
    Array<ShaderBundleShaderCount> compiled;
    Array<ShaderDiagnostic> diagnostics;
    String failedType;
    uint32 failedJobs = 0;
};

// 원문 하나와 그것을 읽은 셰이더 타입 이름 해시다.
struct SourceUse {
    explicit SourceUse(Allocator& allocator) noexcept : virtualPath(allocator), types(allocator) {
    }

    String virtualPath;
    Array<uint64> types;
};

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

void CopyText(String& out, const char* text) noexcept {
    (void)out.TryAssign(StringView(text));
}

} // namespace library_reloader_detail

struct ShaderLibraryReloader::State {
    explicit State(const ShaderLibraryReloaderDesc& source) noexcept
        : desc(source), allocator(*source.allocator), formatDirectory(allocator),
          symbolDirectory(allocator), formats(allocator), sources(allocator) {
        valid = formatDirectory.TryAssign(source.formatDirectory).IsOk() &&
                symbolDirectory.TryAssign(source.symbolDirectory).IsOk() &&
                source.formatDirectory.ByteCount() < library_reloader_detail::FormatDirectoryBytes;
        desc.formatDirectory = formatDirectory.View();
        desc.symbolDirectory = symbolDirectory.View();
    }

    using BuiltFormat = library_reloader_detail::BuiltFormat;
    using SourceUse = library_reloader_detail::SourceUse;
    using BundleCompile = library_reloader_detail::BundleCompile;
    using DropDecision = library_reloader_detail::DropDecision;

    // libraryGate 아래에서 부른다.
    BuiltFormat* FindLocked(StringView formatId) const noexcept {
        for (const UniquePtr<BuiltFormat>& format : formats) {
            if (format->snapshot.definition.Id() == formatId) {
                return format.Get();
            }
        }

        return nullptr;
    }

    // 형식 하나를 bundles로 컴파일한다. 머티리얼 실패는 그 묶음을 빼고 다시 묶는다(공개 헤더 설명).
    // 되살릴 수 없는 실패는 그 오류다(DependencyFailed = 엔진 job 실패 — out에 실패 수·진단).
    Result<void> CompileWithBundles(const ShaderFormatSnapshot* snapshot,
                                    Span<const MaterialShaderBundle> bundles,
                                    const ShaderCompileControl& control,
                                    BundleCompile& out) noexcept {
        using namespace library_reloader_detail;
        out.accepted.Clear();
        if (!out.accepted.TryAppend(bundles)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        DropDecision decision(allocator);
        // 빼면 입력이 줄어들므로 입력 수 + 1번 안에 끝난다.
        for (usize attempt = 0; attempt <= bundles.Size(); ++attempt) {
            ShaderLibraryCookDesc cook = CookDesc(snapshot, control);
            cook.materialBundles = out.accepted.View();
            ShaderLibraryCookReport cooked(allocator);
            out.bytes.Clear();
            const Result<void> compiled = CompileShaderLibrary(cook, cooked, out.bytes);
            if (auto added = AddSources(cooked); !added) {
                return added;
            }

            if (compiled) {
                return CountBundleShaders(out);
            }

            for (const ShaderLibraryCookFormat& line : cooked.formats) {
                out.failedJobs += line.failedJobs;
            }

            if (out.failedType.IsEmpty() && !cooked.failures.IsEmpty()) {
                CopyText(out.failedType, cooked.failures[0].typeName);
            }

            if (auto collected = CollectShaderLibraryDiagnostics(cooked, out.diagnostics);
                !collected) {
                return collected;
            }

            if (auto decided = DecideDrops(compiled, cooked, decision); !decided) {
                return decided;
            }

            if (!decision.recoverable) {
                return Result<void>::Failure(compiled.Error());
            }

            Array<MaterialShaderBundle> kept(allocator);
            for (const MaterialShaderBundle& bundle : out.accepted) {
                if (FindDrop(decision.drops, MaterialShaderBundleId(bundle.shaderSetId)) ==
                        nullptr &&
                    !kept.TryPushBack(bundle)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            out.accepted = Move(kept);
            if (auto moved = MoveDrops(decision.drops, out.dropped); !moved) {
                return moved;
            }
        }

        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    // 받아들인 묶음마다 만든 셰이더를 세고, 하나도 없는 묶음은 뺀다(NoShaders). 라이브러리 byte는
    // 그대로다. 오류: 라이브러리를 열지 못함 CorruptData, 할당 실패.
    Result<void> CountBundleShaders(BundleCompile& out) noexcept {
        using namespace library_reloader_detail;
        if (out.accepted.IsEmpty()) {
            return Result<void>::Success();
        }

        ShaderLibraryView view;
        if (!view.Open(out.bytes.View())) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        HashMap<uint64, uint32> counts(allocator);
        for (uint32 index = 0; index < view.EntryCount(); ++index) {
            auto count = counts.FindOrAdd(view.Entry(index).key.bundleId, uint32{0});
            if (!count) {
                return Result<void>::Failure(count.Error());
            }

            ++*count.Value().value;
        }

        Array<MaterialShaderBundle> kept(allocator);
        for (const MaterialShaderBundle& bundle : out.accepted) {
            const uint64 id = MaterialShaderBundleId(bundle.shaderSetId);
            if (const uint32* count = counts.Find(id)) {
                if (!kept.TryPushBack(bundle) ||
                    !out.compiled.TryPushBack({.bundleId = id, .shaders = *count})) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                continue;
            }

            ShaderDroppedBundle drop(allocator);
            drop.bundleId = id;
            drop.asset = bundle.asset;
            drop.reason = ShaderBundleDropReason::NoShaders;
            if (FindDrop(out.dropped, id) == nullptr && !out.dropped.TryPushBack(Move(drop))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        out.accepted = Move(kept);
        return Result<void>::Success();
    }

    // 받아들인 묶음을 형식에 저장할 사본으로 만든다(libraryGate 밖 — 바꾸기는 호출자가 잠금 아래).
    Result<void> CopyAccepted(Span<const MaterialShaderBundle> accepted,
                              Array<DevelopmentMaterialBundle>& bundles,
                              Array<uint64>& ready) noexcept {
        for (const MaterialShaderBundle& bundle : accepted) {
            auto made = bundles.TryEmplaceBack(allocator);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            DevelopmentMaterialBundle& copy = *made.Value();
            copy.shaderSetId = bundle.shaderSetId;
            copy.asset = bundle.asset;
            if (!copy.formatId.TryAssign(bundle.formatId) ||
                !copy.source.TryAssign(bundle.materialSource) ||
                !copy.traits.TryAppend(bundle.traits) ||
                !copy.vertexInputTypes.TryAppend(bundle.vertexInputTypes)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            const uint64 id = MaterialShaderBundleId(bundle.shaderSetId);
            bool known = false;
            for (const uint64 existing : ready) {
                known = known || existing == id;
            }

            if (!known && !ready.TryPushBack(id)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    ShaderLibraryCookDesc CookDesc(const ShaderFormatSnapshot* const& snapshot,
                                   const ShaderCompileControl& control) const noexcept {
        ShaderLibraryCookDesc cook;
        cook.control = control;
        cook.allocator = &allocator;
        cook.registry = desc.registry;
        cook.formats = Span<const ShaderFormatSnapshot* const>(&snapshot, 1);
        cook.library = desc.library;
        cook.includeDevelopment = desc.includeDevelopment;
        cook.manager = desc.manager;
        cook.files = desc.files;
        cook.debugSymbols = desc.debugSymbols;
        cook.symbolDirectory = desc.symbolDirectory;
        return cook;
    }

    // 보고서의 원문 사용을 의존 지도에 더한다(합집합 — 줄이지 않는다).
    Result<void> AddSources(const ShaderLibraryCookReport& report) noexcept {
        for (const ShaderLibrarySourceUse& use : report.sources) {
            SourceUse* found = nullptr;
            for (SourceUse& existing : sources) {
                if (existing.virtualPath.View() == use.virtualPath.View()) {
                    found = &existing;
                    break;
                }
            }

            if (found == nullptr) {
                auto added = sources.TryEmplaceBack(allocator);
                if (!added || !added.Value()->virtualPath.TryAssign(use.virtualPath.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                found = added.Value();
            }

            for (const uint64 type : use.types) {
                bool known = false;
                for (const uint64 existing : found->types) {
                    known = known || existing == type;
                }

                if (!known && !found->types.TryPushBack(type)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }

        return Result<void>::Success();
    }

    // changed 가운데 의존 지도에 있는 원문의 타입 수(겹침 없이)다.
    Result<uint32> CountAffected(Span<const StringView> changed) noexcept {
        Array<uint64> affected(allocator);
        for (const StringView path : changed) {
            for (const SourceUse& use : sources) {
                if (use.virtualPath.View() != path) {
                    continue;
                }

                for (const uint64 type : use.types) {
                    bool known = false;
                    for (const uint64 existing : affected) {
                        known = known || existing == type;
                    }

                    if (!known && !affected.TryPushBack(type)) {
                        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
                    }
                }
            }
        }

        return Result<uint32>::Success(static_cast<uint32>(affected.Size()));
    }

    ShaderLibraryReloaderDesc desc;
    Allocator& allocator;
    String formatDirectory;
    String symbolDirectory;
    // 만들기·다시 만들기(관리자 Compile)를 차례로 돌린다.
    platform::Mutex compileGate;
    // formats의 byte·revision과 목록을 지킨다(짧게만 잡는다).
    mutable platform::Mutex libraryGate;
    Array<UniquePtr<BuiltFormat>> formats;
    // 의존 지도다(compileGate 아래에서만 바꾸고 읽는다).
    Array<SourceUse> sources;
    bool lastFailed = false;
    bool valid = false;
};

const char* ShaderReloadOutcomeName(ShaderReloadOutcome outcome) noexcept {
    switch (outcome) {
    case ShaderReloadOutcome::NoShaderAffected:
        return "NoShaderAffected";
    case ShaderReloadOutcome::Unchanged:
        return "Unchanged";
    case ShaderReloadOutcome::Rebuilt:
        return "Rebuilt";
    case ShaderReloadOutcome::Failed:
        return "Failed";
    }

    return "unknown";
}

const char* ShaderBundleDropReasonName(ShaderBundleDropReason reason) noexcept {
    switch (reason) {
    case ShaderBundleDropReason::JobFailed:
        return "JobFailed";
    case ShaderBundleDropReason::Collision:
        return "Collision";
    case ShaderBundleDropReason::Inconsistent:
        return "Inconsistent";
    case ShaderBundleDropReason::UnknownVertexInput:
        return "UnknownVertexInput";
    case ShaderBundleDropReason::NoShaders:
        return "NoShaders";
    }

    return "unknown";
}

Result<void> CollectShaderLibraryDiagnostics(const ShaderLibraryCookReport& report,
                                             Array<ShaderDiagnostic>& out) noexcept {
    Array<ShaderDiagnostic> parsed(out.GetAllocator());
    for (const ShaderLibraryCookJobFailure& failure : report.failures) {
        parsed.Clear();
        if (auto read = ParseShaderDiagnostics(failure.diagnostics.View(), parsed); !read) {
            return read;
        }

        if (auto merged = MergeShaderDiagnostics(out, parsed); !merged) {
            return merged;
        }
    }

    return Result<void>::Success();
}

ShaderLibraryReloader::ShaderLibraryReloader(const ShaderLibraryReloaderDesc& desc) noexcept {
    if (desc.allocator != nullptr) {
        auto state = UniquePtr<State>::TryMake(*desc.allocator, desc);
        if (state) {
            state_ = Move(state.Value());
        }
    }
}

ShaderLibraryReloader::~ShaderLibraryReloader() noexcept = default;

Result<void> ShaderLibraryReloader::Build(StringView formatId, ShaderLibraryCookReport& report,
                                          const ShaderCompileControl& control) noexcept {
    using namespace library_reloader_detail;
    if (!state_ || !state_->valid || state_->desc.registry == nullptr ||
        state_->desc.manager == nullptr || formatId.IsEmpty() || state_->desc.renderPaths == 0 ||
        (state_->desc.renderPaths & ~AllShaderRenderPaths) != 0) {
        return Result<void>::Failure(state_ ? ErrorCode::InvalidArgument : ErrorCode::OutOfMemory);
    }

    State& state = *state_;
    platform::LockGuard compile(state.compileGate);
    {
        platform::LockGuard library(state.libraryGate);
        if (state.FindLocked(formatId) != nullptr) {
            return Result<void>::Success();
        }
    }

    auto created = UniquePtr<BuiltFormat>::TryMake(state.allocator, state.allocator);
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    BuiltFormat& format = *created.Value();
    char directory[FormatDirectoryBytes];
    (void)snprintf(directory, sizeof(directory), "%.*s",
                   static_cast<int>(state.formatDirectory.ByteCount()),
                   state.formatDirectory.Data());
    if (!LoadShaderFormatSnapshot(directory, formatId, format.snapshot)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    format.snapshot.definition.renderPaths =
        ShaderRenderPathsForFormat(state.desc.renderPaths, format.snapshot.definition.features);
    format.snapshot.definition.staticLighting = state.desc.staticLighting;
    format.snapshot.definition.rayHitMaterials = state.desc.rayHitMaterials;

    const ShaderFormatSnapshot* snapshot = &format.snapshot;
    const ShaderLibraryCookDesc cook = state.CookDesc(snapshot, control);
    if (auto compiled = CompileShaderLibrary(cook, report, format.bytes); !compiled) {
        (void)state.AddSources(report);
        return compiled;
    }

    if (auto added = state.AddSources(report); !added) {
        return added;
    }

    format.revision = 1;
    platform::LockGuard library(state.libraryGate);
    if (!state.formats.TryPushBack(Move(created.Value()))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<uint64> ShaderLibraryReloader::CopyLibrary(StringView formatId,
                                                  Array<uint8>& out) const noexcept {
    if (!state_) {
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    platform::LockGuard library(state_->libraryGate);
    const auto* format = state_->FindLocked(formatId);
    if (format == nullptr) {
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    out.Clear();
    if (!out.TryAppend(format->bytes.View())) {
        return Result<uint64>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<uint64>::Success(format->revision);
}

uint64 ShaderLibraryReloader::Revision(StringView formatId) const noexcept {
    if (!state_) {
        return 0;
    }

    platform::LockGuard library(state_->libraryGate);
    const auto* format = state_->FindLocked(formatId);
    return format != nullptr ? format->revision : 0;
}

usize ShaderLibraryReloader::FormatCount() const noexcept {
    if (!state_) {
        return 0;
    }

    platform::LockGuard library(state_->libraryGate);
    return state_->formats.Size();
}

Result<void> ShaderLibraryReloader::Reload(Span<const StringView> changed, bool everything,
                                           ShaderReloadReport& report,
                                           const ShaderCompileControl& control) noexcept {
    using namespace library_reloader_detail;
    report.outcome = ShaderReloadOutcome::NoShaderAffected;
    report.affectedTypes = 0;
    report.formats = 0;
    report.changedFormats = 0;
    report.failedJobs = 0;
    report.diagnostics.Clear();
    report.failedType.Clear();
    report.failedFormat.Clear();
    report.dropped.Clear();
    if (!state_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    State& state = *state_;
    platform::LockGuard compile(state.compileGate);
    auto affected = state.CountAffected(changed);
    if (!affected) {
        return Result<void>::Failure(affected.Error());
    }

    report.affectedTypes =
        everything ? static_cast<uint32>(state.desc.registry->Types().Size()) : affected.Value();
    // 직전이 실패였으면 지도에 없는 원문 변경도 다시 시도한다(헤더 주석).
    if (!everything && report.affectedTypes == 0 && !(state.lastFailed && !changed.IsEmpty())) {
        return Result<void>::Success();
    }

    // 만든 형식 목록의 사본이다(formats의 원소는 UniquePtr라 주소가 그대로다 — 다시 만드는 동안
    // 목록이 늘어나지 않는다: Build도 compileGate를 잡는다).
    Array<BuiltFormat*> targets(state.allocator);
    {
        platform::LockGuard library(state.libraryGate);
        for (const UniquePtr<BuiltFormat>& format : state.formats) {
            if (!targets.TryPushBack(format.Get())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }
    }

    bool failed = false;
    for (BuiltFormat* format : targets) {
        ++report.formats;
        // 저장한 묶음(Project)으로 같은 빼기 규칙대로 다시 만든다. 형식 목록과 묶음은 compileGate
        // 아래에서만 바뀐다.
        Array<MaterialShaderBundle> stored(state.allocator);
        for (const DevelopmentMaterialBundle& bundle : format->bundles) {
            if (!stored.TryPushBack(bundle.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        BundleCompile compiled(state.allocator);
        const Result<void> outcome =
            state.CompileWithBundles(&format->snapshot, stored.View(), control, compiled);
        report.failedJobs += compiled.failedJobs;
        const bool anyDropped = !compiled.dropped.IsEmpty();
        // 뺀 묶음과 진단은 복사할 수 없어(할당 실패 가능) 옮긴다. 같은 묶음 id가 다른 형식에서도
        // 빠질 수 있으므로 형식마다 모두 남긴다.
        for (ShaderDroppedBundle& drop : compiled.dropped) {
            if (!report.dropped.TryPushBack(Move(drop))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (ShaderDiagnostic& diagnostic : compiled.diagnostics) {
            if (!report.diagnostics.TryPushBack(Move(diagnostic))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!outcome) {
            if (outcome.Error() != ErrorCode::DependencyFailed) {
                return Result<void>::Failure(outcome.Error());
            }

            failed = true;
            if (report.failedType.IsEmpty() && !compiled.failedType.IsEmpty()) {
                (void)report.failedType.TryAssign(compiled.failedType.View());
                (void)report.failedFormat.TryAssign(format->snapshot.definition.Id());
            }

            continue;
        }

        Array<DevelopmentMaterialBundle> kept(state.allocator);
        Array<uint64> ready(state.allocator);
        if (anyDropped) {
            if (auto copied = state.CopyAccepted(compiled.accepted.View(), kept, ready); !copied) {
                return copied;
            }
        }

        platform::LockGuard library(state.libraryGate);
        if (anyDropped) {
            // stored가 가리키던 옛 사본을 바꾸기 전에 compiled.accepted는 더 쓰지 않는다.
            format->bundles = Move(kept);
            format->ready = Move(ready);
        }

        if (SameBytes(format->bytes.View(), compiled.bytes.View())) {
            continue;
        }

        format->bytes = Move(compiled.bytes);
        ++format->revision;
        ++report.changedFormats;
    }

    state.lastFailed = failed;
    report.outcome = failed                       ? ShaderReloadOutcome::Failed
                     : report.changedFormats != 0 ? ShaderReloadOutcome::Rebuilt
                                                  : ShaderReloadOutcome::Unchanged;
    return Result<void>::Success();
}

Result<void> ShaderLibraryReloader::Rebuild(StringView formatId,
                                            Span<const MaterialShaderBundle> bundles,
                                            ShaderBundleRebuildReport& report,
                                            const ShaderCompileControl& control) noexcept {
    report.outcome = ShaderReloadOutcome::Unchanged;
    report.failedJobs = 0;
    report.dropped.Clear();
    report.compiled.Clear();
    report.diagnostics.Clear();
    report.failedType.Clear();
    if (!state_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    State& state = *state_;
    if (state.desc.library != ShaderLibraryKind::Project || formatId.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard compile(state.compileGate);
    State::BuiltFormat* format = nullptr;
    {
        platform::LockGuard library(state.libraryGate);
        format = state.FindLocked(formatId);
    }

    if (format == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<MaterialShaderBundle> mine(state.allocator);
    for (const MaterialShaderBundle& bundle : bundles) {
        if (bundle.formatId == formatId && !mine.TryPushBack(bundle)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    State::BundleCompile compiled(state.allocator);
    const Result<void> outcome =
        state.CompileWithBundles(&format->snapshot, mine.View(), control, compiled);
    report.failedJobs = compiled.failedJobs;
    report.dropped = Move(compiled.dropped);
    report.diagnostics = Move(compiled.diagnostics);
    (void)report.failedType.TryAssign(compiled.failedType.View());
    if (!outcome) {
        if (outcome.Error() != ErrorCode::DependencyFailed) {
            return Result<void>::Failure(outcome.Error());
        }

        report.outcome = ShaderReloadOutcome::Failed;
        return Result<void>::Success();
    }

    Array<DevelopmentMaterialBundle> kept(state.allocator);
    Array<uint64> ready(state.allocator);
    if (auto copied = state.CopyAccepted(compiled.accepted.View(), kept, ready); !copied) {
        return copied;
    }

    report.compiled = Move(compiled.compiled);
    platform::LockGuard library(state.libraryGate);
    format->bundles = Move(kept);
    format->ready = Move(ready);
    if (library_reloader_detail::SameBytes(format->bytes.View(), compiled.bytes.View())) {
        return Result<void>::Success();
    }

    format->bytes = Move(compiled.bytes);
    ++format->revision;
    report.outcome = ShaderReloadOutcome::Rebuilt;
    return Result<void>::Success();
}

Result<void> ShaderLibraryReloader::ReadyBundles(StringView formatId,
                                                 Array<uint64>& out) const noexcept {
    out.Clear();
    if (!state_) {
        return Result<void>::Success();
    }

    platform::LockGuard library(state_->libraryGate);
    const auto* format = state_->FindLocked(formatId);
    if (format == nullptr) {
        return Result<void>::Success();
    }

    return out.TryAppend(format->ready.View());
}

bool ShaderLibraryReloader::ContainsReadyBundle(StringView formatId,
                                                uint64 bundleId) const noexcept {
    if (!state_) {
        return false;
    }

    platform::LockGuard library(state_->libraryGate);
    const auto* format = state_->FindLocked(formatId);
    if (format == nullptr) {
        return false;
    }

    for (const uint64 ready : format->ready) {
        if (ready == bundleId) {
            return true;
        }
    }

    return false;
}

Result<void> ShaderLibraryReloader::DependentTypes(StringView virtualPath,
                                                   Array<uint64>& out) const noexcept {
    out.Clear();
    if (!state_) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    platform::LockGuard compile(state_->compileGate);
    for (const State::SourceUse& use : state_->sources) {
        if (use.virtualPath.View() == virtualPath) {
            if (!out.TryAppend(use.types.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }
    }

    return Result<void>::Success();
}

bool ShaderLibraryReloader::LastReloadFailed() const noexcept {
    if (!state_) {
        return false;
    }

    platform::LockGuard compile(state_->compileGate);
    return state_->lastFailed;
}

} // namespace rocks::shader
