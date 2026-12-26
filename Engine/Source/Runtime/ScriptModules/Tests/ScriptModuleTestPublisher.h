#pragma once

#include <AssetRuntime/ContentSignature.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Crypto/Signature.h>
#include <ScriptModules/ScriptModuleSignature.h>
#include <ScriptModules/ScriptModuleTrust.h>

// 외부 모듈에 서명하는 시험 도구다.
namespace rocks::test::script_modules {

// 키 둘과 그 키로 서명하는 도구다. 둘째 키만 Storage 권한이 있다.
struct Publisher {
    // 이름 Mod의 판 하한이다.
    static constexpr uint64 Version = 7;

    Publisher() noexcept {
        for (uint8 index = 0; index < 2; ++index) {
            uint8 seed[32]{};
            seed[0] = static_cast<uint8>(index + 1);
            auto made = crypto::Ed25519SigningKey::TryFromSeed(seed);
            if (made) {
                signing[index] = rocks::Move(made.Value());
            }

            keys[index].id.value.low = index + 1;
            keys[index].key = signing[index].PublicKey();
        }

        keys[1].permissions = ScriptPermissions::Storage;
        trust = {"rocks.test", "main", keys, minimums};
    }

    // package를 name 모듈로 서명해 out에 쓴다.
    bool Sign(Span<const uint8> package, usize key, StringView name, uint64 version,
              Array<uint8>& out) const noexcept {
        auto scope = MakeScriptModuleScope("rocks.test", "main", name);
        return scope && WriteScriptModuleEnvelope(out.GetAllocator(), package, signing[key],
                                                  keys[key].id, version, scope.Value(), out);
    }

    crypto::Ed25519SigningKey signing[2];
    TrustedScriptModuleKey keys[2];
    // 하한은 큰 쪽을 쓴다.
    ScriptModuleMinimum minimums[3] = {{"Mod", Version - 2}, {"Mod", Version}, {"Other", 99}};
    ScriptModuleTrust trust;
};

} // namespace rocks::test::script_modules
