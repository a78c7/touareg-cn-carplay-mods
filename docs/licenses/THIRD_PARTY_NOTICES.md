# Third-Party Notices & License Boundaries

As of **v22.0**, the wired CarPlay iAP2 Route Guidance parser (`src/cluster-probe/wired/cl_wired_rg.c` & `cl_wired.c`) is an independent original implementation in this repository.

All independent original components in `a78c7/touareg-cn-carplay-mods` (`src/hud-java`, `src/popup-filter-java`, `src/cluster-probe`, `src/clusterd`, `src/touareg_netd`, `src/vhpatch`, `src/carlife`, `src/voice-climate` — including `VWVoiceClimate.jar`, `vw_homekit`, shortcut generator scripts, and bundled `.shortcut` files — `src/common`, `tools/` excluding `tools/configurator/skincheck/` and including `ultra_dual_theme.js` and `vinyl_music_theme.js`, and all `VW_*` module scripts including `VW_VoiceClimate`) are licensed under **PolyForm Noncommercial License 1.0.0 + `LICENSE.ADDITIONAL-TERMS.md`** (personal, non-commercial use; reselling, paid installation, and commercial bundling strictly prohibited). Note that `vw_homekit` is an independent, non-commercial implementation of the HomeKit Accessory Protocol (HAP-IP) and is **NOT an Apple MFi-certified accessory** (no affiliation with Apple Inc.; HomeKit and Siri are trademarks of Apple Inc.). Shared headers under `src/common/` are dual-licensed under **CC BY-NC-SA 4.0** when statically compiled into `cl_render`. The adapted `src/cl_render/` codebase and its compiled binary `cl_render`, together with `tools/configurator/skincheck/` (`skincheck.c` and its compiled `skincheck.wasm`), are licensed under **CC BY-NC-SA 4.0** without imposing `LICENSE.ADDITIONAL-TERMS.md`; all third-party upstream components bundled or embedded in this repository retain their respective licenses below:

## 1. `LawPaul/MH2p_SD_ModKit` (CC BY-NC-SA 4.0)
- Attribution: LawPaul (<https://github.com/LawPaul/MH2p_SD_ModKit>)
- Components: `USB/Data/`, `USB/Meta/`, optional `AppleCarPlay` and `AndroidAuto` modules under `USB/未选模块/`.
- License text: [`CC-BY-NC-SA-4.0.md`](CC-BY-NC-SA-4.0.md).

## 2. `fifthBro/mh2p-cluster` & `fifthBro/pcm5-androidauto-connect-fix` (CC BY-NC-SA 4.0 / Non-Commercial)
- Attribution: Copyright (c) 2026 fifthBro (<https://fifthbro.github.io>) — <https://github.com/fifthBro/mh2p-cluster>, <https://github.com/fifthBro/pcm5-androidauto-connect-fix>
- Components: `USB/未选模块/VW_HUD_1_RouteGuidance/Update/dio_cluster.so` (v0034), the entire adapted `src/cl_render/` codebase derived from `cluster.c` and its compiled binary `cl_render`, plus `tools/configurator/skincheck/` (`skincheck.c` and `skincheck.wasm`, compiled against `src/cl_render/v23_sandbox.h`) — all distributed under **CC BY-NC-SA 4.0** without imposing `LICENSE.ADDITIONAL-TERMS.md` (embedded third-party files `dash_font.h`, `stb_truetype.h`, `stb_image.h`, `quickjs/`, `wasi-libc`, and LLVM `compiler-rt` retain their respective original licenses below) — and `aafix.jar` / `fix_partition_1008` inside the optional `AndroidAuto` module.
- License text: [`CC-BY-NC-SA-4.0.md`](CC-BY-NC-SA-4.0.md).

## 3. Noto Sans CJK SC (SIL OFL 1.1)
- Pre-rendered bitmap glyph tables (`src/cl_render/dash_font.h`) generated from Noto Sans CJK SC.
- License text: [`NotoSansCJK_OFL.md`](NotoSansCJK_OFL.md).

## 4. `stb_truetype.h` & `stb_image.h` (Public Domain / MIT)
- Attribution: Sean Barrett (<https://github.com/nothings/stb>).
- Used by `src/cl_render/navbox.c` and `src/cl_render/v23_gles.c` for runtime vector glyph rasterization, and by `src/cl_render/v23_media.h` for CarPlay/CarLife album artwork decoding.
- License text: [`stb_PUBLIC_DOMAIN.md`](stb_PUBLIC_DOMAIN.md).

## 5. `zlib` 1.3.1 (zlib License)
- Statically linked into `src/vhpatch` for in-place `viewhandler.zip` patching on the head unit.
- License text: [`zlib_LICENSE.md`](zlib_LICENSE.md).

## 6. TweetNaCl Ed25519 Field & Curve Arithmetic (Public Domain)
- Upstream: <https://tweetnacl.cr.yp.to/> (Daniel J. Bernstein, Bernard van Gastel, Wesley Janssen, Tanja Lange, Peter Schwabe, Sjaak Smetsers).
- Components: Curve25519/Edwards25519 signature verification arithmetic in `src/touareg_netd/ed25519_verify.h` (Public Domain, adapted with streaming SHA-512 and strict RFC 8032 canonical scalar check).

## 7. QuickJS Javascript Engine (MIT License)
- Attribution: Copyright (c) 2017-2021 Fabrice Bellard, Charlie Gordon (<https://bellard.org/quickjs/>).
- Components: Embedded core QuickJS runtime under `src/cl_render/quickjs/`, statically compiled into `cl_render` for the `v23` sandboxed custom cluster theme engine.
- License text: [`QuickJS-MIT.txt`](QuickJS-MIT.txt).

## 8. Monocypher (BSD-2-Clause OR CC0-1.0)
- Attribution: Copyright (c) 2017-2019 Loup Vaillant (<https://monocypher.org/>).
- Components: Embedded cryptographic primitives under `src/voice-climate/vw_homekit/third_party/` (`monocypher.{c,h}` and `monocypher-ed25519.{c,h}`), statically compiled into `vw_homekit` for HAP-IP pairing handshake (SRP-6a / HKDF-SHA-512 / Ed25519) and encrypted session transport (ChaCha20-Poly1305 AEAD).
- License text: [`Monocypher_LICENSE.md`](Monocypher_LICENSE.md).

## 9. wazero (Apache License 2.0), wasi-libc (Apache-2.0 WITH LLVM-exception / MIT / BSD-2-Clause), & LLVM compiler-rt (Apache-2.0 WITH LLVM-exception)
- Attribution:
  - wazero: Copyright 2020-2023 wazero authors (<https://github.com/tetratelabs/wazero>) — Apache License 2.0.
  - wasi-libc: WebAssembly wasi-libc authors (<https://github.com/WebAssembly/wasi-libc>) — Apache License 2.0 with LLVM Exception, incorporating `musl` (Copyright (c) 2005-2020 Rich Felker, et al., MIT License) and `cloudlibc` (Copyright (c) 2015-2017 Nuxi, <https://nuxi.nl/>, BSD-2-Clause License).
  - LLVM `compiler-rt`: LLVM Project (<https://llvm.org/>) — Apache License 2.0 with LLVM Exception.
- Components: wazero (interpreter runtime) is linked into the 「改装设置」 configurator to execute `tools/configurator/skincheck/skincheck.wasm` before saving a custom theme. `skincheck.wasm` is built from `src/cl_render/v23_sandbox.h` and `tools/configurator/skincheck/skincheck.c` (CC BY-NC-SA 4.0, no Additional Terms) plus QuickJS (MIT, see section 7), and statically links `wasi-libc` (`musl` + `cloudlibc`) and LLVM `compiler-rt` via `zig cc -target wasm32-wasi`.
- License texts: [`wazero_Apache-2.0.txt`](wazero_Apache-2.0.txt), [`musl_MIT.txt`](musl_MIT.txt), [`wasi-libc_LLVM_NOTICE.txt`](wasi-libc_LLVM_NOTICE.txt).
