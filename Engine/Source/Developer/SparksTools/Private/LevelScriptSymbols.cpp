#include "LevelScriptSymbols.h"

namespace rocks::sparks::tools::detail {

namespace {

constexpr StringView LevelScriptBaseName = "LevelScript";

} // namespace

uint32 FindModuleClass(const Compilation& compilation, uint32 module, StringView name) noexcept {
    const Span<const Symbol> symbols = compilation.Symbols();
    for (uint32 at = 0; at < symbols.Size(); ++at) {
        if (symbols[at].kind == SymbolKind::Class && symbols[at].module == module &&
            symbols[at].owner == NoSymbol && symbols[at].name == name) {
            return at;
        }
    }

    return NoSymbol;
}

// 상속 순환이 있는 원문에서도 끝나게 심볼 수만큼만 따라간다.
bool DerivesFromLevelScript(const Compilation& compilation, uint32 symbol) noexcept {
    const Span<const Symbol> symbols = compilation.Symbols();
    for (usize step = 0; symbol != NoSymbol && step < symbols.Size(); ++step) {
        if (symbols[symbol].kind == SymbolKind::EngineType &&
            symbols[symbol].name == LevelScriptBaseName) {
            return true;
        }

        symbol = symbols[symbol].base;
    }

    return false;
}

bool IsMemberNameDiagnostic(DiagnosticCode code) noexcept {
    switch (code) {
    case DiagnosticCode::ReservedName:
    case DiagnosticCode::HookName:
    case DiagnosticCode::DuplicateDeclaration:
    case DiagnosticCode::NameConflict:
    case DiagnosticCode::MemberTypeName:
    case DiagnosticCode::HidesInheritedMember:
        return true;
    default:
        return false;
    }
}

bool IsExtensionEventSymbol(const Compilation& compilation, uint32 symbol) noexcept {
    const Span<const Symbol> symbols = compilation.Symbols();
    const Symbol& entry = symbols[symbol];
    return entry.kind == SymbolKind::Event && entry.owner != NoSymbol &&
           symbols[entry.owner].kind == SymbolKind::EngineType;
}

bool CanImportPackage(const Compilation& compilation, uint32 package, uint32 target) noexcept {
    if (package == NoPackage || target == NoPackage || package == target) {
        return package != NoPackage && package == target;
    }

    const PackageManifest& manifest = compilation.Manifest(package);
    for (const ManifestName& name : manifest.Dependencies()) {
        if (manifest.Text(name) == compilation.Manifest(target).Name()) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::sparks::tools::detail
