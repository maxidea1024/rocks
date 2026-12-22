#include "EngineAssetsInternal.h"

#include <AssetRuntime/CookedManifestFile.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/HostCookedTexts.h>
#include <Localization/CatalogBinary.h>
#include <Localization/TextMemory.h>
#include <Platform/File.h>

// 호스트의 쿠킹한 문구 목록 구현이다(Docs/Design/Localization 7.6절 "LZ5b2c3 구현 규칙").
namespace rocks {

namespace {

constexpr LogCategory LogHostCookedTexts{"EngineAssets"};

// 매니페스트 열기 단계 이름의 버퍼 byte 수다(가장 긴 것은 "content signature (<칸>)").
constexpr usize HostManifestStageBytes = 64;
// 문구 파일 경로를 만드는 내장 버퍼의 byte 수다(넘으면 할당한다).
constexpr usize HostTextPathBytes = 256;
// 파일 하나가 strings_에 두는 글자 수(언어, 경로)다.
constexpr usize StringsPerHostText = 2;

// 매니페스트가 받는 크기의 파일은 TextService도 읽을 수 있어야 한다(아니면 맞는 쿠킹으로 시작이
// 실패한다).
static_assert(CookedTextMaxBytes <= MaxCatalogBinaryBytes);

// text를 복사해 strings 끝에 더한다.
Result<void> AddHostTextString(Array<String>& strings, StringView text) noexcept {
    String copy(TextAllocator());
    if (auto assigned = copy.TryAssign(text); !assigned) {
        return assigned;
    }

    return strings.TryPushBack(Move(copy));
}

} // namespace

HostCookedTexts::HostCookedTexts() noexcept : strings_(TextAllocator()), files_(TextAllocator()) {
}

HostCookedTexts::~HostCookedTexts() noexcept = default;

Result<void> HostCookedTexts::Open(StringView cookedRoot) noexcept {
    files_.Clear();
    strings_.Clear();
    StringBuilder<HostManifestStageBytes> stage(TextAllocator());
    CookedManifestOpenInfo info;
    auto manifest = OpenCookedManifest(TextAllocator(), platform::PhysicalFileSystem(), cookedRoot,
                                       engine_assets_detail::RegisteredContentTrust(), stage, info);
    if (!manifest) {
        const ErrorCode error = manifest.Error();
        if constexpr (IsReleaseBuild) {
            Log::Error(LogHostCookedTexts,
                       "The cooked manifest of '{Root}' could not be opened at {Stage}: {Error}; "
                       "cooked texts are not available",
                       cookedRoot, stage.View(), ErrorCodeName(error));
        } else if (error != ErrorCode::NotFound) {
            Log::Warning(LogHostCookedTexts,
                         "The cooked manifest of '{Root}' could not be opened at {Stage}: "
                         "{Error}; cooked texts are not available",
                         cookedRoot, stage.View(), ErrorCodeName(error));
        }

        return Result<void>::Failure(error);
    }

    const Array<CookedManifestText>& rows = manifest.Value().texts;
    Result<void> built = strings_.TryReserve(rows.Size() * StringsPerHostText);
    if (built) {
        built = files_.TryReserve(rows.Size());
    }

    for (usize index = 0; built && index < rows.Size(); ++index) {
        const CookedManifestText& row = rows[index];
        StringBuilder<HostTextPathBytes> path(TextAllocator());
        built = path.TryAppend(cookedRoot);
        if (built) {
            built = path.TryAppend("/");
        }

        if (built) {
            built = AppendCookedTextPath(path, row);
        }

        if (built) {
            built = AddHostTextString(strings_, row.culture.View());
        }

        if (built) {
            built = AddHostTextString(strings_, path.View());
        }
    }

    // 글자를 모두 넣은 뒤에 뷰를 만든다(자리는 잡아 두었다).
    for (usize index = 0; built && index < rows.Size(); ++index) {
        CookedTextFile file;
        file.culture = strings_[index * StringsPerHostText].View();
        file.path = strings_[index * StringsPerHostText + 1].View();
        file.bytes = rows[index].bytes;
        file.hash = rows[index].hash;
        built = files_.TryPushBack(file);
    }

    if (!built) {
        files_.Clear();
        Log::Error(LogHostCookedTexts,
                   "The cooked text file list of '{Root}' could not be built ({Error})", cookedRoot,
                   ErrorCodeName(built.Error()));
    }

    return built;
}

Span<const CookedTextFile> HostCookedTexts::Files() const noexcept {
    return files_.View();
}

} // namespace rocks
