#pragma once

#include <ModuleLoader/ProjectManifestPlugins.h>

#include <Core/Text/StringView.h>

namespace rocks {

// check가 거부한 붙이기와 플러그인 대조 실패의 report 단계 이름이다(ModuleLoadReport::stage — 그
// 문구가 이미 다시 빌드를 안내하므로 호스트는 안내를 덧붙이지 않는다, 30.4절 7 ST7d3).
inline constexpr StringView ProjectManifestPluginsStage = "Plugins";

// 프로젝트 manifest를 붙이기 전에 그 플러그인 목록을 대조하는 쪽이다(Docs/Design/RocksStrata 30.4절
// 5 ST7b2d). 로더는 플러그인 기술자를 모르므로, 기술자를 읽어 켤 플러그인을 푸는 쪽(Launch)이 이
// interface를 구현해 ModuleLoader::TryAttachManifest에 넘긴다.
//
// 호출: 로더 스레드에서, 프로젝트 manifest를 해석한 뒤 라이브러리를 열기 전에 한 번 부른다.
//
// 사용 예:
//   class DescriptorPluginCheck final : public ProjectManifestPluginCheck {
//   public:
//       StringView Check(const ProjectManifestPlugins& plugins) noexcept override {
//           // 기술자로 다시 풀어 plugins.plugins와 다르면 까닭을 돌려준다.
//           return set_.DescribeDifference(plugins.plugins, PluginDifference::Exact, reason_);
//       }
//   };
class ProjectManifestPluginCheck {
public:
    virtual ~ProjectManifestPluginCheck() = default;

    // 받으면 빈 값, 거부하면 까닭(영어 한 문장)이다. 거부하면 TryAttachManifest가 report
    // Incompatible·단계 "Plugins"·이 문구로 실패하고 표는 붙이기 전 그대로다. 돌려준 view는 이
    // 호출이 끝난 뒤에도 로더가 복사할 때까지(check 객체가 다음 Check를 부를 때까지) 유효해야 한다.
    virtual StringView Check(const ProjectManifestPlugins& plugins) noexcept = 0;
};

} // namespace rocks
