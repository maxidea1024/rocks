#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <AssetDatabase/LogicalPath.h>

namespace rocks::asset_import_naming {

inline const AssetImportNameRule* FindRule(const AssetImporterInfo& info, TypeId type,
                                           StringView key) noexcept {
    for (const auto& rule : info.outputNames) {
        if (rule.type == type && (key.IsEmpty() || rule.auxiliaryKey == key)) {
            return &rule;
        }
    }

    return nullptr;
}

// 타입을 바꿔 임포트하거나 이미 접두사가 붙은 이름을 다시 받아도 같은 이름이 된다.
// 표의 접두사는 끝 밑줄 앞에 영숫자만 오므로 두 규칙이 한 위치에서 동시에 맞을 수 없다.
inline StringView UnprefixedName(const AssetImporterInfo& info, StringView name) noexcept {
    while (!name.IsEmpty()) {
        const usize previous = name.ByteCount();
        for (const auto& rule : info.outputNames) {
            if (name.StartsWith(rule.prefix, StringComparison::IgnoreAsciiCase)) {
                name = name.SliceBytes(rule.prefix.ByteCount(),
                                       name.ByteCount() - rule.prefix.ByteCount());
                break;
            }
        }

        if (name.ByteCount() == previous) {
            break;
        }
    }

    return name;
}

inline Result<LogicalPath> PrefixedPath(Allocator& allocator, const LogicalPath& path,
                                        const AssetImporterInfo& info,
                                        const AssetImportNameRule& rule) noexcept {
    const StringView stem = UnprefixedName(info, path.Name());
    if (stem.IsEmpty()) {
        return Result<LogicalPath>::Failure(ErrorCode::InvalidArgument);
    }

    String text(allocator);
    auto step = text.TryAssign(path.Directory());
    if (step) {
        step = text.TryAppend("/");
    }
    if (step) {
        step = text.TryAppend(rule.prefix);
    }
    if (step) {
        step = text.TryAppend(stem);
    }

    return step ? ParseLogicalPath(allocator, text.View())
                : Result<LogicalPath>::Failure(step.Error());
}

inline Result<LogicalPath> AuxiliaryPath(Allocator& allocator, const LogicalPath& main,
                                         const AssetImporterInfo& info, StringView key,
                                         TypeId type) noexcept {
    // 기록에 남아 실제 패키지가 있는 출력은 호출자가 ID로 먼저 찾는다. 이 경로는
    // 지금 새로 만들어야 하는 출력이므로 주 패키지의 구버전 이름에도 현재 접두사를 적용한다.
    if (const auto* rule = FindRule(info, type, key)) {
        return PrefixedPath(allocator, main, info, *rule);
    }

    String text(allocator);
    auto step = text.TryAssign(main.Text());
    if (step) {
        step = text.TryAppend("_");
    }
    if (step) {
        step = text.TryAppend(key);
    }

    return step ? ParseLogicalPath(allocator, text.View())
                : Result<LogicalPath>::Failure(step.Error());
}

} // namespace rocks::asset_import_naming
