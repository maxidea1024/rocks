#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

// Sparks 사전 원천(태그·입력 액션)의 Config 폴더 규칙이다(Docs/Design/RocksStrata 34장 STD170,
// Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D4): 엔진, 프로젝트, 켜진 플러그인 순서로
// 그 Config의 `Tags`·`InputActions`다(플러그인 — Docs/Design/ModularGameplay 6.1절). 셸(태그
// 사전·리터럴 사전 내보내기·편집 World Sparks bridge)과 asset-cook의 Sparks 쿠킹 준비가 같은
// 원천·같은 순서로 사전을 지어 번호가 같게 한다.
namespace rocks {

class ProjectPluginSet;

namespace input {
class ActionNameDictionary;
class ActionNameDictionaryBuilder;
} // namespace input

namespace tags {
class TagDictionary;
class TagDictionaryBuilder;
} // namespace tags

// 원천 폴더 이름이다(Config 폴더 아래 — 엔진이 쓰는 `Config/Tags`·`Config/InputActions`).
inline constexpr StringView SparksTagSourceDirectoryName = "Tags";
inline constexpr StringView SparksActionSourceDirectoryName = "InputActions";

// 사전 원천을 읽는 Config 폴더를 out에 더한다: engineDirectory의 `Config` 다음
// projectConfigDirectory, 그 뒤 plugins의 켜진 플러그인마다 `Config`(의존 순서 — 폴더가 없어도
// 넣는다)다. plugins는 도구 문맥으로 해석한 것이다(ResolveToolPlugins). 이미 out에 있는 폴더는 다시
// 넣지 않는다(엔진 전용이면 둘이 같다). 빈 이름은 건너뛴다.
//
// 사용 예:
//   Array<String> configs(allocator);
//   if (auto collected = CollectSparksConfigDirectories(allocator, layout.EngineDirectory(),
//                                                       layout.ConfigDirectory(), plugins,
//                                                       configs);
//       !collected) {
//       return collected;
//   }
//
// 오류: 경로 합치기·할당 실패.
ROCKS_SPARKSDICTIONARYEXPORT_API Result<void>
CollectSparksConfigDirectories(Allocator& allocator, StringView engineDirectory,
                               StringView projectConfigDirectory, const ProjectPluginSet& plugins,
                               Array<String>& out) noexcept;

// 태그 원천을 builder에 더한다: 등록된 C++ 선언(ROCKS_DEFINE_TAG)과 configs 폴더마다 `Tags`(없는
// 폴더는 건너뛴다). 원천 순서가 같으면 같은 사전(같은 번호)이 나온다. 오류: 할당 실패(폴더 확인·
// 열거·읽기 실패는 builder의 원천 오류로 모여 TryBuild가 보고한다).
ROCKS_SPARKSDICTIONARYEXPORT_API Result<void>
AddSparksTagSources(Allocator& allocator, tags::TagDictionaryBuilder& builder,
                    Span<const String> configs) noexcept;

// 입력 액션 원천을 builder에 더한다: configs 폴더마다 `InputActions`(없는 폴더는 건너뛴다 — Tryout
// BuildGameStartConfig와 같은 원천). 오류: 경로 합치기·원천 읽기·할당 실패.
ROCKS_SPARKSDICTIONARYEXPORT_API Result<void>
AddSparksActionSources(Allocator& allocator, input::ActionNameDictionaryBuilder& builder,
                       Span<const String> configs) noexcept;

// configs의 태그 원천(AddSparksTagSources)으로 사전을 빌드한다. 원천 오류는 report에 줄마다 쓰고
// InvalidArgument다(out은 비었다). C++ 태그 결합(BindNativeTags)은 하지 않는다 — World에 줄
// 사전이면 부르는 쪽이 한다. 그 밖의 오류: 경로·읽기·할당 실패.
//   tags::TagDictionary dictionary(allocator);
//   StringBuilder<1024> report(allocator);
//   if (auto built = BuildSparksTagDictionary(allocator, configs.View(), dictionary, report);
//   !built)
ROCKS_SPARKSDICTIONARYEXPORT_API Result<void>
BuildSparksTagDictionary(Allocator& allocator, Span<const String> configs, tags::TagDictionary& out,
                         StringBuilderBase& report) noexcept;

// configs의 액션 원천(AddSparksActionSources)으로 액션 이름 사전을 빌드한다. 원천 오류는 report에
// 줄마다 쓰고 InvalidArgument다(out은 비었다). 그 밖의 오류: 경로·읽기·할당 실패.
ROCKS_SPARKSDICTIONARYEXPORT_API Result<void>
BuildSparksActionDictionary(Allocator& allocator, Span<const String> configs,
                            input::ActionNameDictionary& out, StringBuilderBase& report) noexcept;

} // namespace rocks
