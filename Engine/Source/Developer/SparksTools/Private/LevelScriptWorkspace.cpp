#include <Core/Text/StringBuilder.h>
#include <SparksTools/LevelScriptWorkspace.h>
#include "LevelScriptSymbols.h"
#include "Workspace.h"

namespace rocks::sparks::tools {

namespace {

using namespace detail;

constexpr usize WorkspaceProblemBytes = 256;
constexpr usize WorkspaceNewPathBytes = 256;
constexpr char WorkspacePathSeparator = '/';
constexpr char WorkspaceNameSeparator = '.';

// 작업 공간을 한 번 컴파일한 것이다.
struct WorkspaceCompilation {
    explicit WorkspaceCompilation(Allocator& allocator) noexcept
        : sources(allocator), diagnostics(allocator), compilation(allocator, sources),
          modules(allocator), packages(allocator) {
    }

    SourceSet sources;
    DiagnosticList diagnostics;
    Compilation compilation;
    // 작업 공간 파일마다 모듈 번호(Module이 아니면 NoModule), 패키지마다 compilation 패키지 번호다.
    Array<uint32> modules;
    Array<uint32> packages;
};

// 이름을 바꾸면 없어질 수 있는 진단인지다.
bool IsNameDiagnostic(DiagnosticCode code) noexcept {
    return IsMemberNameDiagnostic(code) || code == DiagnosticCode::ImportConflict ||
           code == DiagnosticCode::ModulePathCaseConflict ||
           code == DiagnosticCode::ModuleFolderConflict;
}

// path가 folder 아래(그 자신 제외)인지다. 대소문자를 무시한다.
bool IsUnderFolder(StringView path, StringView folder) noexcept {
    return path.ByteCount() > folder.ByteCount() &&
           path.Data()[folder.ByteCount()] == WorkspacePathSeparator &&
           path.StartsWith(folder, StringComparison::IgnoreAsciiCase);
}

StringView LastPathName(StringView path) noexcept {
    usize begin = path.ByteCount();
    while (begin > 0 && path.Data()[begin - 1] != WorkspacePathSeparator) {
        --begin;
    }

    return StringView(path.Data() + begin, path.ByteCount() - begin);
}

// 도구 이름(`Levels.Stage01.Stage01`)을 모듈 경로와 클래스 이름으로 나눈다. 점이 없는 이름(C++
// 클래스)이거나 한쪽이 비면 거짓이다.
bool SplitToolName(StringView toolName, StringView& modulePath, StringView& name) noexcept {
    usize dot = toolName.ByteCount();
    while (dot > 0 && toolName.Data()[dot - 1] != WorkspaceNameSeparator) {
        --dot;
    }

    if (dot <= 1 || dot == toolName.ByteCount()) {
        return false;
    }

    modulePath = StringView(toolName.Data(), dot - 1);
    name = StringView(toolName.Data() + dot, toolName.ByteCount() - dot);
    return true;
}

StringView WithoutSourceExtension(StringView path) noexcept {
    return StringView(path.Data(), path.ByteCount() - SourceExtension.ByteCount());
}

} // namespace

struct LevelScriptWorkspace::State {
    explicit State(Allocator& allocator) noexcept
        : workspace(allocator), compiled(allocator), dependencies(allocator),
          dependencyEnds(allocator) {
    }

    Result<void> Fill(WorkspaceCompilation& into) noexcept {
        return workspace.AddTo(into.sources, into.compilation, into.diagnostics, into.modules,
                               into.packages);
    }

    Result<void> CollectDependencies() noexcept {
        for (const uint32 package : compiled.packages) {
            if (compiled.compilation.PackageIsValid(package)) {
                const PackageManifest& manifest = compiled.compilation.Manifest(package);
                for (const ManifestName& name : manifest.Dependencies()) {
                    if (auto pushed = dependencies.TryPushBack(manifest.Text(name)); !pushed) {
                        return pushed;
                    }
                }
            }

            if (auto pushed = dependencyEnds.TryPushBack(dependencies.Size()); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 도구 이름이 toolName인 타입의 심볼이다. Sparks 클래스면 file에 그 파일의 번호를 둔다.
    // 모르는 이름이거나 package의 모듈이 import할 수 없으면 NoSymbol이다.
    uint32 FindUsableType(usize package, StringView toolName, usize& file) const noexcept {
        const Compilation& compilation = compiled.compilation;
        StringView modulePath;
        StringView name;
        if (SplitToolName(toolName, modulePath, name)) {
            file = FindModuleFile(modulePath);
            if (file == workspace.Files().Size() ||
                !CanImportPackage(compilation, compiled.packages[package],
                                  compiled.packages[workspace.Files()[file].package])) {
                return NoSymbol;
            }

            return FindModuleClass(compilation, compiled.modules[file], name);
        }

        file = workspace.Files().Size();
        const Span<const Symbol> symbols = compilation.Symbols();
        for (uint32 at = 0; at < symbols.Size(); ++at) {
            if (symbols[at].kind == SymbolKind::EngineType && symbols[at].name == toolName) {
                return at;
            }
        }

        return NoSymbol;
    }

    // 모듈 import 경로가 modulePath인 작업 공간 파일의 번호다. 없으면 파일 수다.
    usize FindModuleFile(StringView modulePath) const noexcept {
        const usize count = workspace.Files().Size();
        for (usize at = 0; at < count; ++at) {
            const uint32 module = compiled.modules[at];
            if (module != NoModule && compiled.compilation.ModuleImportPath(module) == modulePath) {
                return at;
            }
        }

        return count;
    }

    // type과 기반 체인의 이벤트를 가까운 클래스부터 out에 더한다. package의 모듈이 볼 수 없는 확장
    // 이벤트와 가려진 이름은 뺀다.
    Result<void> CollectEvents(usize package, uint32 type,
                               Array<LevelScriptReferenceEvent>& out) const noexcept {
        const Compilation& compilation = compiled.compilation;
        const Span<const Symbol> symbols = compilation.Symbols();
        uint32 owner = type;
        // 상속 순환이 있는 원문에서도 끝나게 심볼 수만큼만 따라간다.
        for (usize step = 0; owner != NoSymbol && step < symbols.Size(); ++step) {
            for (uint32 at = 0; at < symbols.Size(); ++at) {
                const Symbol& entry = symbols[at];
                if (entry.owner != owner ||
                    (entry.kind != SymbolKind::EngineEvent && entry.kind != SymbolKind::Event)) {
                    continue;
                }

                if (IsExtensionEventSymbol(compilation, at) &&
                    !CanImportPackage(compilation, compiled.packages[package],
                                      compilation.ModulePackage(entry.module))) {
                    continue;
                }

                bool listed = false;
                for (const LevelScriptReferenceEvent& known : out) {
                    listed = listed || known.name == entry.name;
                }

                if (!listed) {
                    if (auto pushed = out.TryPushBack({entry.name, symbols[owner].name}); !pushed) {
                        return pushed;
                    }
                }
            }

            owner = symbols[owner].base;
        }

        return Result<void>::Success();
    }

    // 작업 공간 파일 index의 모듈에 있는 최상위 클래스 name을 out에 둔다.
    void Describe(usize index, StringView name, LevelScriptClass& out) const noexcept {
        const WorkspaceFile& file = workspace.Files()[index];
        const uint32 module = compiled.modules[index];
        out = LevelScriptClass{};
        out.name = name;
        out.package = file.package;
        out.modulePath = compiled.compilation.ModuleImportPath(module);
        out.file = file.full.View();
        const uint32 symbol = FindModuleClass(compiled.compilation, module, name);
        if (symbol == NoSymbol) {
            return;
        }

        const Symbol& found = compiled.compilation.Symbols()[symbol];
        out.name = found.name;
        out.declared = true;
        out.levelScript = DerivesFromLevelScript(compiled.compilation, symbol);
        out.open = (found.flags & SymbolFlags::Open) != 0;
    }

    Workspace workspace;
    WorkspaceCompilation compiled;
    // 패키지마다 [앞 끝, 끝) 구간이다. 글자는 compiled의 manifest에 있다.
    Array<StringView> dependencies;
    Array<usize> dependencyEnds;
};

LevelScriptWorkspace::LevelScriptWorkspace(Allocator& allocator) noexcept : allocator_(allocator) {
}

LevelScriptWorkspace::~LevelScriptWorkspace() noexcept = default;

Result<bool> LevelScriptWorkspace::Load(platform::FileSystem& files, Span<const StringView> paths,
                                        Span<const StringView> schemaFolders,
                                        String& problem) noexcept {
    state_.Reset();
    problem.Clear();
    auto made = UniquePtr<State>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<bool>::Failure(made.Error());
    }

    State& state = *made.Value();
    StringBuilder<WorkspaceProblemBytes> reason(allocator_);
    bool ioFailure = false;
    auto loaded = state.workspace.Load(files, paths, schemaFolders, reason, ioFailure);
    if (!loaded) {
        return loaded;
    }

    if (!loaded.Value()) {
        if (auto assigned = problem.TryAssign(reason.View()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    WorkspaceCompilation& compiled = state.compiled;
    if (auto filled = state.Fill(compiled); !filled) {
        return Result<bool>::Failure(filled.Error());
    }

    if (auto staged = compiled.compilation.SetLastStage(CompilationStage::Names); !staged) {
        return Result<bool>::Failure(staged.Error());
    }

    if (auto checked = compiled.compilation.Check(compiled.diagnostics); !checked) {
        return Result<bool>::Failure(checked.Error());
    }

    if (auto collected = state.CollectDependencies(); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    state_ = Move(made.Value());
    return Result<bool>::Success(true);
}

usize LevelScriptWorkspace::PackageCount() const noexcept {
    return state_ ? state_->compiled.packages.Size() : 0;
}

LevelScriptPackage LevelScriptWorkspace::Package(usize index) const noexcept {
    const Compilation& compilation = state_->compiled.compilation;
    const uint32 package = state_->compiled.packages[index];
    LevelScriptPackage result;
    result.name = compilation.Manifest(package).Name();
    result.root = state_->workspace.RootPath(static_cast<uint32>(index));
    result.valid = compilation.PackageIsValid(package);
    if (result.valid) {
        const usize begin = index == 0 ? 0 : state_->dependencyEnds[index - 1];
        result.fullProfile = compilation.Manifest(package).GetProfile() == Profile::Full;
        result.dependencies =
            state_->dependencies.View().Slice(begin, state_->dependencyEnds[index] - begin);
    }

    return result;
}

bool LevelScriptWorkspace::FindClass(StringView toolName, LevelScriptClass& out) const noexcept {
    StringView modulePath;
    StringView name;
    if (!state_ || !SplitToolName(toolName, modulePath, name)) {
        return false;
    }

    const usize file = state_->FindModuleFile(modulePath);
    if (file == state_->workspace.Files().Size()) {
        return false;
    }

    state_->Describe(file, name, out);
    return true;
}

Result<bool> LevelScriptWorkspace::FindReferenceType(usize package, Span<const StringView> classes,
                                                     LevelScriptReferenceType& out) const noexcept {
    out.Clear();
    if (package >= PackageCount()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    const State& state = *state_;
    for (const StringView toolName : classes) {
        usize file = 0;
        const uint32 type = state.FindUsableType(package, toolName, file);
        if (type == NoSymbol) {
            continue;
        }

        if (file < state.workspace.Files().Size()) {
            const WorkspaceFile& found = state.workspace.Files()[file];
            StringBuilder<WorkspaceNewPathBytes> module(allocator_);
            module.Append(Package(found.package).name);
            module.Append(StringView(&WorkspacePathSeparator, 1));
            module.Append(WithoutSourceExtension(found.modulePath.View()));
            if (module.HasFailed()) {
                return Result<bool>::Failure(module.Status().Error());
            }

            if (auto assigned = out.module.TryAssign(module.View()); !assigned) {
                return Result<bool>::Failure(assigned.Error());
            }
        }

        out.type = state.compiled.compilation.Symbols()[type].name;
        if (auto collected = state.CollectEvents(package, type, out.events); !collected) {
            out.Clear();
            return Result<bool>::Failure(collected.Error());
        }

        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

bool LevelScriptWorkspace::CanDerive(StringView engineType) const noexcept {
    if (!state_) {
        return false;
    }

    const Compilation& compilation = state_->compiled.compilation;
    for (uint32 schema = 0; schema < compilation.SchemaCount(); ++schema) {
        if (!compilation.SchemaIsValid(schema)) {
            continue;
        }

        const BindingSchema& types = compilation.Schema(schema);
        for (const SchemaType& type : types.Types()) {
            if (type.kind == SchemaTypeKind::Object && types.Text(type.name) == engineType) {
                return type.scriptExtensible;
            }
        }
    }

    return false;
}

LevelScriptPathState LevelScriptWorkspace::PathState(usize package, StringView path,
                                                     LevelScriptClass* found) const noexcept {
    if (!state_) {
        return LevelScriptPathState::Free;
    }

    const Span<const WorkspaceFile> files = state_->workspace.Files();
    for (usize at = 0; at < files.Size(); ++at) {
        if (files[at].kind != WorkspaceFileKind::Module || files[at].package != package) {
            continue;
        }

        const StringView module = WithoutSourceExtension(files[at].modulePath.View());
        if (IsUnderFolder(path, module)) {
            return LevelScriptPathState::Blocked;
        }

        if (IsUnderFolder(module, path)) {
            return LevelScriptPathState::Taken;
        }

        if (!EqualsIgnoringAsciiCase(module, path)) {
            continue;
        }

        LevelScriptClass existing;
        state_->Describe(at, LastPathName(module), existing);
        if (!existing.levelScript) {
            return LevelScriptPathState::Taken;
        }

        if (found != nullptr) {
            *found = existing;
        }

        return LevelScriptPathState::LevelScript;
    }

    return LevelScriptPathState::Free;
}

Result<LevelScriptFileCheck> LevelScriptWorkspace::CheckNewFile(usize package, StringView path,
                                                                StringView source,
                                                                String& problem) const noexcept {
    using Checked = Result<LevelScriptFileCheck>;
    problem.Clear();
    if (package >= PackageCount() || path.IsEmpty()) {
        return Checked::Failure(ErrorCode::InvalidArgument);
    }

    StringBuilder<WorkspaceProblemBytes> reason(allocator_);
    const auto answer = [&](LevelScriptFileCheck check) noexcept {
        if (reason.HasFailed()) {
            return Checked::Failure(reason.Status().Error());
        }

        if (auto assigned = problem.TryAssign(reason.View()); !assigned) {
            return Checked::Failure(assigned.Error());
        }

        return Checked::Success(check);
    };

    if (!Package(package).valid) {
        reason.AppendFormat("The SparksPackage.json5 in '{}' has errors.", Package(package).root);
        return answer(LevelScriptFileCheck::Rejected);
    }

    const LevelScriptPathState state = PathState(package, path);
    if (state == LevelScriptPathState::Blocked) {
        reason.AppendFormat("A folder of '{}' is a .spark file in the package '{}'.", path,
                            Package(package).name);
        return answer(LevelScriptFileCheck::Rejected);
    }

    if (state != LevelScriptPathState::Free) {
        reason.AppendFormat("'{}' is already used in the package '{}'.", path,
                            Package(package).name);
        return answer(LevelScriptFileCheck::NameTaken);
    }

    StringBuilder<WorkspaceNewPathBytes> file(allocator_);
    file.Append(path);
    file.Append(SourceExtension);
    auto made = UniquePtr<WorkspaceCompilation>::TryMake(allocator_, allocator_);
    if (!made || file.HasFailed()) {
        return Checked::Failure(ErrorCode::OutOfMemory);
    }

    WorkspaceCompilation& compiled = *made.Value();
    if (auto filled = state_->Fill(compiled); !filled) {
        return Checked::Failure(filled.Error());
    }

    auto id = compiled.sources.TryAdd(file.View(), source, compiled.diagnostics);
    if (!id) {
        return Checked::Failure(id.Error());
    }

    if (auto added =
            compiled.compilation.AddModule(compiled.packages[package], id.Value(), file.View());
        !added) {
        return Checked::Failure(added.Error());
    }

    if (auto staged = compiled.compilation.SetLastStage(CompilationStage::Rules); !staged) {
        return Checked::Failure(staged.Error());
    }

    if (auto checked = compiled.compilation.Check(compiled.diagnostics); !checked) {
        return Checked::Failure(checked.Error());
    }

    // 이름과 상관없는 진단이 하나라도 있으면 다른 이름으로도 되지 않는다.
    const Diagnostic* first = nullptr;
    bool nameOnly = true;
    for (const Diagnostic& diagnostic : compiled.diagnostics.View()) {
        if (diagnostic.Source().index != id.Value().index) {
            continue;
        }

        const bool name = IsNameDiagnostic(diagnostic.Code());
        if (first == nullptr || (nameOnly && !name)) {
            first = &diagnostic;
        }

        nameOnly = nameOnly && name;
    }

    if (first == nullptr) {
        return Checked::Success(LevelScriptFileCheck::Ok);
    }

    if (auto appended = AppendDiagnosticCode(reason, static_cast<uint32>(first->Code()));
        !appended) {
        return Checked::Failure(appended.Error());
    }

    reason.AppendFormat(": {}", first->Message());
    return answer(nameOnly ? LevelScriptFileCheck::NameTaken : LevelScriptFileCheck::Rejected);
}

} // namespace rocks::sparks::tools
