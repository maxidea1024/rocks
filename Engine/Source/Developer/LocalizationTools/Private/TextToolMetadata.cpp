#include "TextToolCommand.h"

#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>

// text-* 명령의 메타데이터 문구 모으기다(Docs/Design/Localization 7.3절 "LZ5a2d2a 구현 규칙" —
// 모으기, "LZ5c3e2a 구현 규칙" — text-sync·text-fix-ids 공용).
namespace rocks {

namespace {

// 모으지 못한 항목을 알릴 귀속 파일 경로다. problem의 모듈은 늘 입력 모듈 가운데 하나다
// (GatherMetadataTexts 계약 — 아니면 Fatal).
StringView ToolMetadataProblemFile(Span<const MetadataGatherModule> modules,
                                   const MetadataGatherProblem& problem) noexcept {
    for (const MetadataGatherModule& module : modules) {
        if (module.name.View() == problem.module.View()) {
            return module.idsFile.View();
        }
    }

    platform::Fatal("A metadata gather problem names a module that was not given");
}

// 모으지 못한 항목의 영어 메시지다(7.3절 "LZ5a2d2a 구현 규칙"). command는 명령 이름이다.
Result<String> ToolMetadataProblemMessage(Allocator& allocator, StringView command,
                                          const MetadataGatherProblem& problem) noexcept {
    if (problem.error == ErrorCode::NotFound) {
        return TryFormat(allocator,
                         "type '{}' of module {} is not registered; the {} host must load every "
                         "reflection module",
                         problem.context.View(), problem.module.View(), command);
    }

    if (problem.error == ErrorCode::AlreadyExists) {
        return TryFormat(allocator,
                         "type '{}' is listed again in module {}; a type belongs to one module",
                         problem.context.View(), problem.module.View());
    }

    return TryFormat(
        allocator, "the metadata texts of '{}' in module {} could not be gathered ({})",
        problem.context.View(), problem.module.View(), StringView(ErrorCodeName(problem.error)));
}

} // namespace

Result<int32> TextToolCommand::GatherMetadata(TypeRegistry& types, usize& texts,
                                              usize& errors) noexcept {
    texts = 0;
    errors = MetadataErrors();
    Array<MetadataGatherProblem> problems(TextMemory());
    for (usize index = 0; index < roots_.Size(); ++index) {
        const Span<const MetadataGatherModule> modules = MetadataModules(index);
        if (auto gathered =
                GatherMetadataTexts(types, modules, roots_[index].metadataDomains, problems);
            !gathered) {
            return Failed(gathered.Error());
        }

        for (const MetadataGatherProblem& problem : problems) {
            ++errors;
            auto message = ToolMetadataProblemMessage(TextMemory(), name_, problem);
            if (!message) {
                return Failed(message.Error());
            }

            if (auto printed = PrintDiagnostic(true, ToolMetadataProblemFile(modules, problem), 0,
                                               0, message.Value().View());
                !printed) {
                return Result<int32>::Failure(printed.Error());
            }
        }

        for (const TextSyncDomain& domain : roots_[index].metadataDomains) {
            texts += domain.texts.Size();
        }
    }

    return Result<int32>::Success(TextToolExitSuccess);
}

} // namespace rocks
