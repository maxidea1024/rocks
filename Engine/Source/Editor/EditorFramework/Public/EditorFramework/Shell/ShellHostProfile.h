#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class ModuleLoader;
struct TargetProfile;
class TypeRegistry;

namespace shader {

struct ShaderFormatFacts;

} // namespace shader

} // namespace rocks

namespace rocks::editor {

class EditorAssetSession;

// 이 에디터가 쓰는 호스트 프로필과 셰이더 형식을 읽는 셸 서비스다. 조명 굽기와 에셋 편집기의 번역이
// 쿠킹과 같은 대상을 고르게 한다. 부를 때마다 설정 파일을 다시 읽으므로 고친 설정이 바로 반영된다.
// 프레임마다 부르지 않는다.
//
// 사용 예(머티리얼 편집기 창):
//   TargetProfile profile(allocator);
//   Array<shader::ShaderFormatFacts> formats(allocator);
//   if (auto read = args.hostProfile->Read(profile, formats); !read) { ... }
//   const shader::ShaderFormatFacts* format = FindHostMaterialFormat(profile, formats.View());
//
// 수명: 넘긴 모듈 로더, 종류 등록부, 에셋 세션은 이 객체보다 오래 산다. UI 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API ShellHostProfile {
public:
    ShellHostProfile(Allocator& allocator, ModuleLoader& modules, TypeRegistry& types,
                     EditorAssetSession& assets) noexcept;
    ShellHostProfile(const ShellHostProfile&) = delete;
    ShellHostProfile& operator=(const ShellHostProfile&) = delete;

    // 프로필과 알려진 셰이더 형식 전부를 읽는다. compilable을 주면 이 컴퓨터에서 컴파일할 수 있는
    // 형식의 id도 읽는다. 실패하면 까닭을 Error 로그에 남긴다. 오류: 쿠커 모듈을 올리지 못함,
    // 프로필이나 형식을 읽지 못함, 할당 실패.
    Result<void> Read(TargetProfile& profile, Array<shader::ShaderFormatFacts>& formats,
                      Array<String>* compilable = nullptr) noexcept;

    // 프로필만 읽는다(메시 LOD 그룹처럼 셰이더 형식이 필요 없는 곳). 실패하면 까닭을 Error 로그에
    // 남긴다. 오류: 쿠커 모듈을 올리지 못함, 프로필을 읽지 못함, 할당 실패.
    Result<void> ReadProfile(TargetProfile& profile) noexcept;

    // 쿠킹 설정의 렌더 경로(ShaderRenderPathBits)를 읽는다. 머티리얼 번역 대상이 표면을 저장하는
    // 방식을 정할 때 쓴다(MakeMaterialCookTarget). 실패하면 까닭을 Error 로그에 남긴다. 오류: 쿠커
    // 모듈을 올리지 못함, 설정을 읽지 못함, 할당 실패.
    Result<void> ReadRenderPaths(uint32& renderPaths) noexcept;

    // 호스트 서비스를 찾을 로더다.
    ModuleLoader& Modules() const noexcept {
        return modules_;
    }

    EditorAssetSession& Assets() const noexcept {
        return assets_;
    }

private:
    // 프로필과 쿠킹 설정의 타입을 가진 모듈을 올린다.
    Result<void> LoadConfigModule() noexcept;

    Allocator& allocator_;
    ModuleLoader& modules_;
    TypeRegistry& types_;
    EditorAssetSession& assets_;
};

} // namespace rocks::editor
