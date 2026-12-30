#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformTranslation.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <MaterialSchema/MaterialQualityLevel.h>

namespace rocks::editor {

// HLSL Code 탭에서 고른 형식과 품질의 코드다(Docs/Design/MaterialEditor 14.6a절 MED96). 고르지
// 않았으면 아무 일도 하지 않는다. 화면을 모른다. 소유 스레드 전용이다.
//
// 사용 예:
//   code.Choose(&platform, material::MaterialQualityLevel::High);
//   ... 프레임마다 code.Update(diagnosedCount, canReadGraph, isTabShown);
//   if (!code.IsPending() && code.Revision() != shown) { Show(code.Source(), code.Errors()); }
//   code.Stop();
class MaterialPlatformCode final {
public:
    MaterialPlatformCode(Allocator& allocator, const MaterialPlatformSources& sources) noexcept
        : allocator_(allocator), sources_(sources), source_(allocator), errors_(allocator) {
    }

    MaterialPlatformCode(const MaterialPlatformCode&) = delete;
    MaterialPlatformCode& operator=(const MaterialPlatformCode&) = delete;

    const MaterialPlatforms& Platforms() const noexcept {
        return *sources_.platforms;
    }

    // platform은 Platforms의 것이거나 null(고르지 않음)이다.
    void Choose(const MaterialPlatform* platform, material::MaterialQualityLevel quality) noexcept;

    const MaterialPlatform* Platform() const noexcept {
        return platform_;
    }

    material::MaterialQualityLevel Quality() const noexcept {
        return quality_;
    }

    // materialRevision과 canRead는 MaterialPlatformStats::Update와 같다.
    void Update(uint64 materialRevision, bool canRead, bool isShown) noexcept;
    bool NeedsFrames(uint64 materialRevision, bool canRead, bool isShown) const noexcept;
    // 더는 번역하지 않는다. 마지막 결과는 남는다.
    void Stop() noexcept;

    // 고른 것을 아직 번역하지 않았는가다. 그러면 Source와 Errors는 앞에 고른 것의 결과다.
    bool IsPending() const noexcept {
        return isPending_;
    }

    // 번역하지 못했으면 비었고 Errors가 까닭이다. 다음 Update까지 유효하다.
    StringView Source() const noexcept {
        return source_.View();
    }

    Span<const String> Errors() const noexcept {
        return errors_.View();
    }

    // 결과가 바뀔 때마다 커진다(처음 1).
    uint64 Revision() const noexcept {
        return revision_;
    }

private:
    Allocator& allocator_;
    MaterialPlatformSources sources_;
    const MaterialPlatform* platform_ = nullptr;
    material::MaterialQualityLevel quality_ = material::MaterialQualityLevel::High;
    String source_;
    Array<String> errors_;
    uint64 translatedMaterial_ = 0;
    uint64 revision_ = 1;
    bool isPending_ = false;
    bool isStopped_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
