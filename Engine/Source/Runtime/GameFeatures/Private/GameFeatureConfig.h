#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::detail {

// 기능 플러그인 폴더(directory)의 설정 파일을 Feature 층에 넣고 바로 적용한다
// (Docs/Design/ModularGameplay 7.1절). 태그는 기능 이름이다. 반환: 넣은 파일이 있는지. 있으면
// 나중에 RemoveGameFeatureConfig로 뺀다. 거부된 파일은 자리와 이유를 Error로 남긴다. 실패하면
// 아무것도 남지 않는다. 오류: 거부된 파일 InvalidArgument, 파일 읽기 실패, 할당 실패.
Result<bool> ApplyGameFeatureConfig(config::ConfigContext& settings, StringView feature,
                                    StringView directory) noexcept;

// 넣은 것을 모두 빼고 바로 적용한다. 실패하면 Error를 남긴다.
void RemoveGameFeatureConfig(config::ConfigContext& settings, StringView feature) noexcept;

} // namespace rocks::detail
