#include <Core/Memory/UniquePtr.h>
#include <SparksTools/LevelScriptEdit.h>
#include "LevelScriptPlanner.h"
#include "LspText.h"
#include "Workspace.h"

namespace rocks::sparks::tools {

namespace {

using namespace detail;

constexpr usize LevelScriptProblemBytes = 256;

// 디스크에서 한 번 읽은 작업 공간을, 레벨 스크립트의 내용만 바꿔 가며 컴파일한다.
class DiskLevelScriptCompiler final : public LevelScriptCompiler {
public:
    explicit DiskLevelScriptCompiler(Allocator& allocator) noexcept
        : allocator_(allocator), workspace_(allocator), key_(allocator) {
    }

    // 작업 공간을 읽고 file의 내용을 text에 둔다. 값 false는 읽지 못했거나 file이 작업 공간의
    // 모듈이 아님이고 까닭이 problem에 있다. 실패: 할당 실패.
    Result<bool> Load(platform::FileSystem& files, Span<const StringView> paths,
                      Span<const StringView> schemaFolders, StringView file, String& text,
                      StringBuilderBase& problem) noexcept {
        bool ioFailure = false;
        auto loaded = workspace_.Load(files, paths, schemaFolders, problem, ioFailure);
        if (!loaded || !loaded.Value()) {
            return loaded;
        }

        if (auto made = LspPathKey(file, key_); !made) {
            return Result<bool>::Failure(made.Error());
        }

        auto found = FindFile();
        if (!found) {
            return Result<bool>::Failure(found.Error());
        }

        if (found.Value() == nullptr) {
            problem.AppendFormat("'{}' is not a module of a Sparks package in the workspace.",
                                 file);
            return Result<bool>::Success(false);
        }

        const Array<char>& bytes = found.Value()->text;
        const StringView source(bytes.Data(), bytes.Size());
        if (auto assigned = text.TryAssign(source); !assigned) {
            if (assigned.Error() == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(assigned.Error());
            }

            problem.AppendFormat("'{}' is not valid UTF-8.", file);
            return Result<bool>::Success(false);
        }

        return Result<bool>::Success(true);
    }

    Result<bool> Compile(StringView text, LevelScriptCompiled& out,
                         StringBuilderBase&) noexcept override {
        compiled_.Reset(); // 작업 공간의 원문을 바꾸기 전에 그것을 본 컴파일을 놓는다
        auto keyOf = [](StringView path, String& key) noexcept { return LspPathKey(path, key); };
        if (auto overlaid = workspace_.Overlay(key_.View(), text, keyOf); !overlaid) {
            return overlaid;
        }

        auto made = UniquePtr<Compiled>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<bool>::Failure(made.Error());
        }

        compiled_ = Move(made.Value());
        Compiled& compiled = *compiled_;
        if (auto added =
                workspace_.AddTo(compiled.sources, compiled.compilation, compiled.diagnostics,
                                 compiled.modules, compiled.packages);
            !added) {
            return Result<bool>::Failure(added.Error());
        }

        if (auto staged = compiled.compilation.SetLastStage(CompilationStage::Rules); !staged) {
            return Result<bool>::Failure(staged.Error());
        }

        if (auto checked = compiled.compilation.Check(compiled.diagnostics); !checked) {
            return Result<bool>::Failure(checked.Error());
        }

        auto found = FindFile();
        if (!found) {
            return Result<bool>::Failure(found.Error());
        }

        out.compilation = &compiled.compilation;
        out.sources = &compiled.sources;
        out.diagnostics = &compiled.diagnostics;
        out.module =
            found.Value() == nullptr
                ? NoModule
                : compiled.modules[static_cast<usize>(found.Value() - workspace_.Files().Data())];
        return Result<bool>::Success(true);
    }

private:
    struct Compiled {
        explicit Compiled(Allocator& allocator) noexcept
            : sources(allocator), diagnostics(allocator), compilation(allocator, sources),
              modules(allocator), packages(allocator) {
        }

        SourceSet sources;
        DiagnosticList diagnostics;
        Compilation compilation;
        Array<uint32> modules;
        Array<uint32> packages;
    };

    // key_의 모듈 파일이다(없으면 nullptr).
    Result<const WorkspaceFile*> FindFile() noexcept {
        String key(allocator_);
        for (const WorkspaceFile& file : workspace_.Files()) {
            if (file.kind != WorkspaceFileKind::Module) {
                continue;
            }

            if (auto made = LspPathKey(file.full.View(), key); !made) {
                return Result<const WorkspaceFile*>::Failure(made.Error());
            }

            if (key.View() == key_.View()) {
                return Result<const WorkspaceFile*>::Success(&file);
            }
        }

        return Result<const WorkspaceFile*>::Success(nullptr);
    }

    Allocator& allocator_;
    Workspace workspace_;
    String key_;
    UniquePtr<Compiled> compiled_;
};

} // namespace

Result<bool> EditLevelScript(Allocator& allocator, platform::FileSystem& files,
                             Span<const StringView> paths, Span<const StringView> schemaFolders,
                             StringView file, const LevelScriptEditRequest& request,
                             LevelScriptEdit& out) noexcept {
    out.Clear();
    DiskLevelScriptCompiler compiler(allocator);
    String text(allocator);
    StringBuilder<LevelScriptProblemBytes> problem(allocator);
    auto loaded = compiler.Load(files, paths, schemaFolders, file, text, problem);
    if (!loaded) {
        return loaded;
    }

    if (!loaded.Value()) {
        if (problem.HasFailed()) {
            return Result<bool>::Failure(problem.Status().Error());
        }

        if (auto assigned = out.problem.TryAssign(problem.View()); !assigned) {
            return Result<bool>::Failure(assigned.Error());
        }

        return Result<bool>::Success(false);
    }

    return PlanLevelScriptEdit(allocator, compiler, text.View(), request, out);
}

} // namespace rocks::sparks::tools
