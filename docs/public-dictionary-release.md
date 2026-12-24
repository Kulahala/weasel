# Public dictionary updater

Bundled Rime Ice baseline used for Windows verification: [iDvel/rime-ice at a324536f](https://github.com/iDvel/rime-ice/tree/a324536f15d62f0f46315c4ee93f58d01d294342). For repeatable release builds, check out that exact public upstream commit before running `python presets/bundle_rime_ice.py --src <rime-ice-checkout>`; retain the generated `output/data/rime-ice-public-tables.txt` in the installer. The updater discovers newer upstream commits independently at runtime.

Only `8105.dict.yaml`, `base.dict.yaml`, `ext.dict.yaml`, `tencent.dict.yaml` and `others.dict.yaml` may be updated. Older profile shadows are accepted only when their exact bytes (including normalized local checkout line endings) match known public Git blobs. The additional historical allowlist comes from [the official upstream tree at 927e1cf1](https://github.com/iDvel/rime-ice/tree/927e1cf1d3eeb9bf4be85e3f684dba4dd485b6f6/cn_dicts):

| Public upstream file | Public Git blob ID |
| --- | --- |
| base.dict.yaml | 459b42f03909402b5b6ae74e1cdc9b1c169fbae9 |
| ext.dict.yaml | 8bfaa9d17cc14a19a3f6cc0e55d8fb158e1755e2 |
| tencent.dict.yaml | cc0311a390480607a7bd804025aa5d1e5556e196 |

Verify using `git ls-tree <upstream-commit> cn_dicts/base.dict.yaml cn_dicts/ext.dict.yaml cn_dicts/tencent.dict.yaml` in a clone of the official upstream. The allowlist stores public provenance only, never user dictionary content.

## Verify or build

- Use the Windows x64 and x86 MSVC developer environments to compile `test/public-dictionary-core-test.cpp` with `/std:c++17 /EHsc /utf-8 /IWeaselDeployer` and link `bcrypt.lib`. Run its executable with a fresh nonexistent directory under a disposable test root. See the CI workflow for exact commands. For the live upstream smoke test compile `test/public-dictionary-upstream-test.cpp` with the same options, the Boost 1.84 headers (`/I<BOOST_ROOT>`) and both `bcrypt.lib` and `winhttp.lib`; network is opt-in and downloaded files remain in that disposable directory.
- Use the existing Weasel release workflow, including the normal Boost/librime/WinSparkle and NSIS build steps; the updater itself has no redistributable beyond current Windows CNG/WinHTTP libraries. The app-level build must deploy the TSF, server and deployer binaries from the same revision so the maintenance acknowledgement and menu commands agree.
- Verified Release MSBuild builds: x64 and Win32. Win32 keeps its existing librime ABI; no x64 reranker or ONNX runtime is required for the dictionary updater. Native ARM64 end-to-end behavior has not been verified. Validate actual language-bar interaction and resume on Windows before relying on the updater in production.

The language bar has one manual dictionary check/update entry. It pins upstream metadata, checks known public overrides, and asks once before migration and download. If already current, it reports that no update is required. Cancel performs no migration or download. Unknown overrides are never changed. Migration uses its existing verified journal and deployment; if migration fails no download is attempted. No download/install occurs automatically; the automatic check only updates the indicator.
