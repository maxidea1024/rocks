#pragma once

#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <Meta/TypeSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::editor {

// 새 SoundGraph·SoundGraphPatch의 문서를 채운다(Docs/Design/AudioSystem 3.60a.4절). SoundGraph는
// 주 그래프에 On Play와 Mono 출력을 둔다. Patch의 주 그래프는 비어 있다(On Play는 Patch에서 쓸 수
// 없다). EditorAssetSession::CreateAsset의 초기화 함수가 부른다.
//
// type은 args.object의 타입이다. 오류: 둘 중 하나가 아닌 type이나 registry의 Name pool이 패키지
// Registry의 것과 다름 InvalidArgument, 객체 조회 오류, FillNewGraphDocument의 오류. 실패하면
// args.failure도 채운다.
//
// 사용 예:
//   const auto init = AssetCreateInitializer::CreateLambda(
//       [registry, type](const AssetCreateInitArgs& args) noexcept {
//           return FillNewSoundGraph(*registry, type, args);
//       });
Result<void> FillNewSoundGraph(const nodegraph::NodeTypeRegistry& registry, TypeId type,
                               const AssetCreateInitArgs& args) noexcept;

} // namespace rocks::editor
